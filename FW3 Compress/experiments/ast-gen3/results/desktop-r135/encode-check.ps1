param([Parameter(Mandatory)][string]$Scratch,
[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3"
if(!(Test-Path "$Scratch/stream/engine.hpp")){
    python "$PSScriptRoot/prepare.py" $Scratch
    if($LASTEXITCODE){throw 'prepare'}
}
$env:TEMP=$env:TMP=$Scratch
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$Scratch"
cl /O2 /MT /nologo /EHsc /std:c++20 /DNDEBUG /DNOMINMAX /arch:AVX2 /I"$Scratch/stream" /I"$g/stream" /I"$r/vendor/libdeflate" /I"$r/build/_deps/engine_xxhash-src" "$PSScriptRoot/encode-check.cpp" "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:encode-check.exe
"@|Set-Content "$Scratch/encode-check.cmd" -Encoding ascii
& "$Scratch/encode-check.cmd"
if($LASTEXITCODE){throw 'compile'}
