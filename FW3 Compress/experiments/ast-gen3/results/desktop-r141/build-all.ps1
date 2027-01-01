param([Parameter(Mandatory)][string]$Scratch,
[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$work=(New-Item -ItemType Directory -Path $Scratch).FullName
$env:TEMP=$env:TMP=$work
foreach($mode in 134,141,142,143){& "$PSScriptRoot/build.ps1" -Scratch $work -Mode $mode -Vcvars $Vcvars}
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$work"
cl /nologo /O2 /MT /std:c++20 /EHsc "$PSScriptRoot/../desktop-r135/match.cpp" /Fe:match.exe
"@|Set-Content "$work/match.cmd" -Encoding ascii
& "$work/match.cmd"
if($LASTEXITCODE){throw 'match compile'}
(Get-Content "$PSScriptRoot/../desktop-r135/match.cpp" -Raw).Replace('count==1000','count==1125')|Set-Content "$work/match1125.cpp" -Encoding ascii
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$work"
cl /nologo /O2 /MT /std:c++20 /EHsc match1125.cpp
"@|Set-Content "$work/boundary.cmd" -Encoding ascii
& "$work/boundary.cmd"
if($LASTEXITCODE){throw 'boundary compile'}
