param([Parameter(Mandatory)][string]$Scratch,
[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$work=(New-Item -ItemType Directory -Path $Scratch).FullName
$env:TEMP=$env:TMP=$work
foreach($mode in 134,138,139){& "$PSScriptRoot/disk.ps1" -Scratch $work -Mode $mode -Vcvars $Vcvars}
& "$PSScriptRoot/build.ps1" -Scratch "$work/test" -Vcvars $Vcvars
& "$PSScriptRoot/safety.ps1" -Scratch "$work/test" -Vcvars $Vcvars
& "$PSScriptRoot/compare.ps1" -Scratch $work -Vcvars $Vcvars
& "$PSScriptRoot/encode.ps1" -Scratch $work -Vcvars $Vcvars
& "$PSScriptRoot/encode-check.ps1" -Scratch "$work/v140" -Vcvars $Vcvars
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$work"
cl /nologo /O2 /MT /std:c++20 /EHsc "$PSScriptRoot/match.cpp" /Fe:match.exe
"@|Set-Content "$work/match.cmd" -Encoding ascii
& "$work/match.cmd"
if($LASTEXITCODE){throw 'match compile'}
