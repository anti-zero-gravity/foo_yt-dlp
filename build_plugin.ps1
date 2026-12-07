param(
    [switch]$RebuildSdk
)

$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot

$vsRoot   = 'W:\tool\VisualStudio\2022Community'
$msbuild  = Join-Path $vsRoot 'MSBuild\Current\Bin\MSBuild.exe'
$vcvars64 = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars64.bat'
$vcvars32 = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars32.bat'
$sdkRoot  = 'N:\Program Files (x86)\Windows Kits\10'
$sdkVer   = '10.0.26100.0'

foreach ($reqPath in @($msbuild, $vcvars64, $vcvars32, (Join-Path $sdkRoot "Include\$sdkVer\um\windows.h"))) {
    if (-not (Test-Path -LiteralPath $reqPath)) {
        Write-Error "Required toolchain file not found: $reqPath"
    }
}

# 1. Ensure 32-bit playsound.exe exists
$playsoundExe = Join-Path $PSScriptRoot 'build\playsound.exe'
if (-not (Test-Path -LiteralPath $playsoundExe)) {
    Write-Host '=== Building 32-bit playsound.exe ==='
    & (Join-Path $PSScriptRoot 'build_playsound.ps1')
}

$sdkProjects = @(
    @{ Name = 'pfc';                         Proj = 'sdk\pfc\pfc.vcxproj' },
    @{ Name = 'libPPUI';                     Proj = 'sdk\libPPUI\libPPUI.vcxproj' },
    @{ Name = 'foobar2000_SDK';              Proj = 'sdk\foobar2000\SDK\foobar2000_SDK.vcxproj' },
    @{ Name = 'foobar2000_sdk_helpers';      Proj = 'sdk\foobar2000\helpers\foobar2000_sdk_helpers.vcxproj' },
    @{ Name = 'foobar2000_component_client'; Proj = 'sdk\foobar2000\foobar2000_component_client\foobar2000_component_client.vcxproj' }
)

function Build-ArchTarget {
    param(
        [string]$ArchLabel,      # 'x64' or 'x86'
        [string]$MsbuildPlat,    # 'x64' or 'Win32'
        [string]$SdkLibSub,      # 'x64' or 'x86'
        [string]$VcvarsBat,
        [uint16]$ExpectedMachine # 0x8664 or 0x014C
    )

    $sdkLibDir = Join-Path $PSScriptRoot "build\sdk_lib\$ArchLabel"
    $sdkObjDir = Join-Path $PSScriptRoot "build\sdk_obj\$ArchLabel"
    $plugObjDir = Join-Path $PSScriptRoot "build\plugin_obj\$ArchLabel"
    $plugOutDir = Join-Path $PSScriptRoot "build\$ArchLabel"

    foreach ($d in @($sdkLibDir, $sdkObjDir, $plugObjDir, $plugOutDir)) {
        if (-not (Test-Path -LiteralPath $d)) {
            New-Item -ItemType Directory -Path $d | Out-Null
        }
    }

    $wtlInc = Join-Path $PSScriptRoot 'sdk\wtl\lib\native\include'
    $winInc = "$sdkRoot\Include\$sdkVer\ucrt;$sdkRoot\Include\$sdkVer\um;$sdkRoot\Include\$sdkVer\shared;$sdkRoot\Include\$sdkVer\winrt;$sdkRoot\Include\$sdkVer\cppwinrt"
    $winLib = "$sdkRoot\Lib\$sdkVer\ucrt\$SdkLibSub;$sdkRoot\Lib\$sdkVer\um\$SdkLibSub"
    $winBin = "$sdkRoot\bin\$sdkVer\$SdkLibSub"

    # 2. Build & cache SDK static libraries if needed
    $missingLibs = @()
    foreach ($sp in $sdkProjects) {
        $libFile = Join-Path $sdkLibDir "$($sp.Name).lib"
        if ($RebuildSdk -or (-not (Test-Path -LiteralPath $libFile))) {
            $missingLibs += $sp
        }
    }

    if ($missingLibs.Count -gt 0) {
        Write-Host "=== Building foobar2000 SDK static libraries ($ArchLabel, $($missingLibs.Count) project(s)) ==="
        $msbLines = @(
            '@echo off',
            "call `"$VcvarsBat`" >nul",
            'if errorlevel 1 exit /b 1',
            "set `"INCLUDE=%INCLUDE%;$winInc;$wtlInc`"",
            "set `"LIB=%LIB%;$winLib`"",
            "set `"PATH=%PATH%;$winBin`""
        )
        foreach ($sp in $missingLibs) {
            $projFull = Join-Path $PSScriptRoot $sp.Proj
            $intDir   = ($sdkObjDir -replace '\\', '/') + "/$($sp.Name)/"
            $outDir   = ($sdkLibDir -replace '\\', '/') + '/'
            $msbLines += "`"$msbuild`" `"$projFull`" /nologo /m /v:minimal /t:Build /p:Configuration=Release /p:Platform=$MsbuildPlat /p:UseEnv=true /p:BuildProjectReferences=false /p:OutDir=`"$outDir`" /p:IntDir=`"$intDir`" /p:TargetName=$($sp.Name)"
            $msbLines += 'if errorlevel 1 exit /b 1'
        }

        $sdkBat = Join-Path $sdkObjDir "_build_sdk_$ArchLabel.bat"
        [System.IO.File]::WriteAllLines($sdkBat, $msbLines, [System.Text.Encoding]::Default)
        cmd.exe /d /c "`"$sdkBat`""
        if ($LASTEXITCODE -ne 0) {
            Write-Error "SDK static library build failed for $ArchLabel (exit code $LASTEXITCODE)"
        }
    } else {
        Write-Host "=== Using cached foobar2000 SDK static libraries ($ArchLabel) ==="
    }

    # 3. Compile resource & plugin C++ sources and link foo_fb2k_playsound.dll
    Write-Host "=== Building foo_fb2k_playsound.dll ($ArchLabel) ==="
    $resFile = Join-Path $plugObjDir 'foo_fb2k_playsound.res'
    $dllFile = Join-Path $plugOutDir 'foo_fb2k_playsound.dll'
    $pdbFile = Join-Path $plugOutDir 'foo_fb2k_playsound.pdb'
    $sharedLib = Join-Path $PSScriptRoot "sdk\foobar2000\shared\shared-$MsbuildPlat.lib"

    $cppFiles = @(
        'src\plugin\config.cpp',
        'src\plugin\preferences.cpp',
        'src\plugin\playsound_runner.cpp',
        'src\plugin\wav_renderer.cpp',
        'src\plugin\youtube_utils.cpp',
        'src\plugin\youtube_manager.cpp',
        'src\plugin\youtube_input.cpp',
        'src\plugin\output_snd.cpp',
        'src\plugin\main.cpp'
    )
    $quotedCpp = ($cppFiles | ForEach-Object { "`"$(Join-Path $PSScriptRoot $_)`"" }) -join ' '
    $objFiles  = ($cppFiles | ForEach-Object {
        $stem = [System.IO.Path]::GetFileNameWithoutExtension($_)
        "`"$(Join-Path $plugObjDir "$stem.obj")`""
    }) -join ' '

    $sdkLibFiles = ($sdkProjects | ForEach-Object { "`"$(Join-Path $sdkLibDir "$($_.Name).lib")`"" }) -join ' '
    $sysLibs = 'kernel32.lib user32.lib gdi32.lib comdlg32.lib comctl32.lib advapi32.lib shell32.lib shlwapi.lib ole32.lib oleaut32.lib uuid.lib uxtheme.lib msimg32.lib urlmon.lib winmm.lib'
    $machFlag = if ($ArchLabel -eq 'x64') { '/MACHINE:X64' } else { '/MACHINE:X86' }

    $plugLines = @(
        '@echo off',
        "call `"$VcvarsBat`" >nul",
        'if errorlevel 1 exit /b 1',
        "set `"INCLUDE=%INCLUDE%;$winInc;$wtlInc`"",
        "set `"LIB=%LIB%;$winLib`"",
        "set `"PATH=%PATH%;$winBin`"",
        "rc.exe /nologo /I`"$PSScriptRoot\src\plugin`" /fo`"$resFile`" `"$PSScriptRoot\src\plugin\foo_fb2k_playsound.rc`"",
        'if errorlevel 1 exit /b 1',
        "cl.exe /nologo /c /MP /EHsc /MD /O2 /Oi /Ot /Gy /GL /GS- /GF /fp:fast /W3 /we4715 /d2notypeopt /std:c++20 /utf-8 /DUNICODE /D_UNICODE /DNDEBUG /D_WINDLL /DFB2K_PLUGIN_BUILD /I`"$PSScriptRoot\src\plugin`" /I`"$PSScriptRoot\sdk\foobar2000`" /I`"$PSScriptRoot\sdk`" /I`"$wtlInc`" /Fo`"$plugObjDir\\`" $quotedCpp",
        'if errorlevel 1 exit /b 1',
        "link.exe /nologo /DLL $machFlag /LTCG /OPT:REF /OPT:ICF /SUBSYSTEM:WINDOWS /DEBUG /PDB:`"$pdbFile`" /OUT:`"$dllFile`" $objFiles `"$resFile`" $sdkLibFiles `"$sharedLib`" $sysLibs",
        'if errorlevel 1 exit /b 1'
    )

    $plugBat = Join-Path $plugObjDir "_build_plugin_$ArchLabel.bat"
    [System.IO.File]::WriteAllLines($plugBat, $plugLines, [System.Text.Encoding]::Default)
    cmd.exe /d /c "`"$plugBat`""
    if ($LASTEXITCODE -ne 0) {
        Write-Error "Plugin build failed for $ArchLabel (exit code $LASTEXITCODE)"
    }

    # Verify PE header of built DLL
    $bytes    = [System.IO.File]::ReadAllBytes($dllFile)
    $peOff    = [System.BitConverter]::ToInt32($bytes, 0x3C)
    $machine  = [System.BitConverter]::ToUInt16($bytes, $peOff + 4)
    $fileChar = [System.BitConverter]::ToUInt16($bytes, $peOff + 22)
    $isDll    = (($fileChar -band 0x2000) -ne 0)

    Write-Host ("PE Check ($ArchLabel) -> {0} ({1} bytes, Machine=0x{2:X4}, IsDll={3})" -f $dllFile, $bytes.Length, $machine, $isDll)
    if (($machine -ne $ExpectedMachine) -or (-not $isDll)) {
        Write-Error "PE verification failed for $dllFile"
    }
}

Build-ArchTarget -ArchLabel 'x64' -MsbuildPlat 'x64'   -SdkLibSub 'x64' -VcvarsBat $vcvars64 -ExpectedMachine 0x8664
Build-ArchTarget -ArchLabel 'x86' -MsbuildPlat 'Win32' -SdkLibSub 'x86' -VcvarsBat $vcvars32 -ExpectedMachine 0x014C

# 4. Package dist/foo_fb2k_playsound.fb2k-component (ZIP archive)
$distDir = Join-Path $PSScriptRoot 'dist'
if (-not (Test-Path -LiteralPath $distDir)) {
    New-Item -ItemType Directory -Path $distDir | Out-Null
}

$pkgPath = Join-Path $distDir 'foo_fb2k_playsound.fb2k-component'
if (Test-Path -LiteralPath $pkgPath) {
    Remove-Item -LiteralPath $pkgPath -Force
}

Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem

$fs = [System.IO.File]::Open($pkgPath, [System.IO.FileMode]::CreateNew)
try {
    $zip = New-Object System.IO.Compression.ZipArchive($fs, [System.IO.Compression.ZipArchiveMode]::Create, $false)
    try {
        $entries = @(
            @{ Src = (Join-Path $PSScriptRoot 'build\x86\foo_fb2k_playsound.dll'); Entry = 'foo_fb2k_playsound.dll' },
            @{ Src = $playsoundExe;                                                Entry = 'playsound.exe' },
            @{ Src = (Join-Path $PSScriptRoot 'build\x64\foo_fb2k_playsound.dll'); Entry = 'x64/foo_fb2k_playsound.dll' },
            @{ Src = $playsoundExe;                                                Entry = 'x64/playsound.exe' }
        )
        foreach ($item in $entries) {
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $zip,
                $item.Src,
                $item.Entry,
                [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally {
        $zip.Dispose()
    }
} finally {
    $fs.Dispose()
}

# Verify package entries
$verifyZip = [System.IO.Compression.ZipFile]::OpenRead($pkgPath)
try {
    Write-Host "=== Packaged: $pkgPath ==="
    foreach ($e in $verifyZip.Entries) {
        Write-Host ("  - {0} ({1} bytes)" -f $e.FullName, $e.Length)
    }
} finally {
    $verifyZip.Dispose()
}

Write-Host 'BUILD_PLUGIN_SUCCESS'
