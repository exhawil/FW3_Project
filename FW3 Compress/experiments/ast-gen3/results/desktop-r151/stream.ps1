param([string]$Scratch,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$env:TEMP=$env:TMP=$Scratch
python "$PSScriptRoot/stream.py" $Scratch
if($LASTEXITCODE){throw "generate"}
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$Scratch" || exit /b 1
cl /O2 /MT /nologo /EHsc /std:c++20 /DNDEBUG /DNOMINMAX /arch:AVX2 /I"$Scratch/stream154" /I"$Scratch" /I"$r/AST/Gen3/stream" /I"$r/vendor/libdeflate" /I"$r/build/_deps/engine_xxhash-src" "$PSScriptRoot/stream.cpp" "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:stream.exe
"@|Set-Content "$Scratch/build.cmd" -Encoding ascii
& "$Scratch/build.cmd"
if($LASTEXITCODE){throw 'build'}
