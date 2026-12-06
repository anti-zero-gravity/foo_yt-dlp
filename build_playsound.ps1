$ErrorActionPreference = 'Stop'
Set-Location -LiteralPath $PSScriptRoot

$vsRoot = 'W:\tool\VisualStudio\2022Community'
$vcvars32 = Join-Path $vsRoot 'VC\Auxiliary\Build\vcvars32.bat'
$sdkRoot = 'N:\Program Files (x86)\Windows Kits\10'
$sdkVer = '10.0.26100.0'

if (-not (Test-Path -LiteralPath $vcvars32)) {
    Write-Error "vcvars32.bat not found at: $vcvars32"
}
if (-not (Test-Path -LiteralPath (Join-Path $sdkRoot "Include\$sdkVer\um\windows.h"))) {
    Write-Error "Windows SDK ($sdkVer) not found at: $sdkRoot"
}

if (-not (Test-Path -LiteralPath 'build')) {
    New-Item -ItemType Directory -Path 'build' | Out-Null
}

# Build batch reproducing original playsound.vcxproj (Release|Win32, no PGO)
$batContent = @"
@echo off
call "$vcvars32" >nul
if errorlevel 1 exit /b 1

set "INCLUDE=%INCLUDE%;$sdkRoot\Include\$sdkVer\ucrt;$sdkRoot\Include\$sdkVer\um;$sdkRoot\Include\$sdkVer\shared;$sdkRoot\Include\$sdkVer\winrt;$sdkRoot\Include\$sdkVer\cppwinrt"
set "LIB=%LIB%;$sdkRoot\Lib\$sdkVer\ucrt\x86;$sdkRoot\Lib\$sdkVer\um\x86"
set "PATH=%PATH%;$sdkRoot\bin\$sdkVer\x86"

cl.exe /nologo /c /W3 /Gy /Oi /O2 /Ot /GL /sdl /permissive /MT /Zc:wchar_t- /std:c++latest /source-charset:utf-8 /DWIN32 /DNDEBUG /D_WIN32_WINNT=0x0600 /D_MBCS /Fo"build\playsound.obj" "src\playsound.cpp"
if errorlevel 1 exit /b 1

link.exe /nologo /OUT:"build\playsound.exe" /SUBSYSTEM:WINDOWS /OPT:REF /OPT:ICF /LTCG /DEBUG:NONE /DYNAMICBASE:NO /NXCOMPAT:NO "build\playsound.obj" winmm.lib kernel32.lib
if errorlevel 1 exit /b 1
"@

$tempBat = Join-Path $PSScriptRoot 'build\_run_cl_x86.bat'
[System.IO.File]::WriteAllText($tempBat, $batContent, [System.Text.Encoding]::Default)

cmd.exe /d /c "`"$tempBat`""
if ($LASTEXITCODE -ne 0) {
    Write-Error "Build failed with exit code $LASTEXITCODE"
}

# Verify PE Header (Machine == 0x014C x86, DYNAMIC_BASE == 0, NX_COMPAT == 0)
$exePath  = Join-Path $PSScriptRoot 'build\playsound.exe'
$exeBytes = [System.IO.File]::ReadAllBytes($exePath)
$peOffset = [System.BitConverter]::ToInt32($exeBytes, 0x3C)
$machine  = [System.BitConverter]::ToUInt16($exeBytes, $peOffset + 4)
$dllChars = [System.BitConverter]::ToUInt16($exeBytes, $peOffset + 24 + 70)

$isX86  = ($machine -eq 0x014C)
$aslrOn = (($dllChars -band 0x0040) -ne 0)
$depOn  = (($dllChars -band 0x0100) -ne 0)

Write-Host ("PE Verification -> Size: {0} bytes, Machine: 0x{1:X4} (x86={2}), DllCharacteristics: 0x{3:X4} (ASLR={4}, DEP={5})" -f $exeBytes.Length, $machine, $isX86, $dllChars, $aslrOn, $depOn)

if (-not $isX86 -or $aslrOn -or $depOn) {
    Write-Error 'PE verification failed: build spec (32-bit, ASLR off, DEP off) not satisfied!'
}

Write-Host 'BUILD_SUCCESS: build\playsound.exe'
