$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot

$vsRoot   = 'W:\tool\VisualStudio\2022Community'
$vcvars64 = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars64.bat'
$vcvars32 = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars32.bat'
$sdkRoot  = 'N:\Program Files (x86)\Windows Kits\10'
$sdkVer   = '10.0.26100.0'

function Invoke-ArchTests {
    param(
        [string]$ArchLabel,
        [string]$SdkLibSub,
        [string]$VcvarsBat
    )

    $outDir = Join-Path $PSScriptRoot "build\tests\$ArchLabel"
    if (-not (Test-Path -LiteralPath $outDir)) {
        New-Item -ItemType Directory -Path $outDir | Out-Null
    }

    $winInc = "$sdkRoot\Include\$sdkVer\ucrt;$sdkRoot\Include\$sdkVer\um;$sdkRoot\Include\$sdkVer\shared"
    $winLib = "$sdkRoot\Lib\$sdkVer\ucrt\$SdkLibSub;$sdkRoot\Lib\$sdkVer\um\$SdkLibSub"
    $winBin = "$sdkRoot\bin\$sdkVer\$SdkLibSub"

    $exePath = Join-Path $outDir 'test_core.exe'
    $batPath = Join-Path $outDir "_build_test_$ArchLabel.bat"

    $srcs = @(
        'tests\test_core.cpp',
        'src\plugin\config.cpp',
        'src\plugin\playsound_runner.cpp',
        'src\plugin\wav_renderer.cpp',
        'src\plugin\youtube_utils.cpp',
        'src\plugin\ffmpeg_media_input.cpp'
    )
    $quotedSrcs = ($srcs | ForEach-Object { "`"$(Join-Path $PSScriptRoot $_)`"" }) -join ' '

    $lines = @(
        '@echo off',
        "call `"$VcvarsBat`" >nul",
        'if errorlevel 1 exit /b 1',
        "set `"INCLUDE=%INCLUDE%;$winInc`"",
        "set `"LIB=%LIB%;$winLib`"",
        "set `"PATH=%PATH%;$winBin`"",
        "cl.exe /nologo /EHsc /MD /O2 /W3 /std:c++20 /utf-8 /DUNICODE /D_UNICODE /DNDEBUG /I`"$PSScriptRoot\src\plugin`" /Fo`"$outDir\\`" $quotedSrcs /link /SUBSYSTEM:CONSOLE /OUT:`"$exePath`" kernel32.lib user32.lib advapi32.lib shell32.lib shlwapi.lib ole32.lib urlmon.lib winmm.lib",
        'if errorlevel 1 exit /b 1'
    )

    [System.IO.File]::WriteAllLines($batPath, $lines, [System.Text.Encoding]::Default)
    cmd.exe /d /c "`"$batPath`""
    if ($LASTEXITCODE -ne 0) {
        Write-Error "Failed to compile test_core ($ArchLabel)"
    }

    & $exePath
    if ($LASTEXITCODE -ne 0) {
        Write-Error "Unit tests FAILED for $ArchLabel"
    }
}

Invoke-ArchTests -ArchLabel 'x64' -SdkLibSub 'x64' -VcvarsBat $vcvars64
Invoke-ArchTests -ArchLabel 'x86' -SdkLibSub 'x86' -VcvarsBat $vcvars32

Write-Host 'ALL_TESTS_PASSED'
