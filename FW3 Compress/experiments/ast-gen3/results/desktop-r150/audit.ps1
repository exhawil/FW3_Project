param([string]$Scratch,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3"
$lab="$PSScriptRoot/../desktop-r135"
$env:TEMP=$env:TMP=$Scratch
python "$PSScriptRoot/../desktop-r144/prepare.py" $Scratch 148
if($LASTEXITCODE){throw 'generate'}
$dst="$Scratch/v148"
@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$dst"
cl /O2 /MT /nologo /EHsc /std:c++20 /DNDEBUG /DNOMINMAX /DARM=148 /arch:AVX2 /I"$dst/stream" /I"$lab" /I"$g/stream" /I"$g/experiments/ast-research" /I"$r/vendor/libdeflate" /I"$r/build/_deps/engine_xxhash-src" "$PSScriptRoot/audit.cpp" "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:audit.exe
"@|Set-Content "$dst/audit.cmd" -Encoding ascii
& "$dst/audit.cmd"
if($LASTEXITCODE){throw 'build'}
