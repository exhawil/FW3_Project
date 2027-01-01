param([string]$Scratch,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$env:TEMP=$env:TMP=$Scratch
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$Scratch" || exit /b 1
cl /nologo /O2 /MT /std:c++20 /EHsc /DNDEBUG "$PSScriptRoot/windows.cpp" /Fe:windows.exe || exit /b 1
"@|Set-Content "$Scratch/first.cmd" -Encoding ascii
& "$Scratch/first.cmd"
if($LASTEXITCODE){throw 'probe build'}
