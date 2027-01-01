param([string]$Scratch,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3"
foreach($arm in 127,134){
    $include=if($arm -eq 127){"$g/stream"}else{"$Scratch/v134/stream"}
    $line=@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$Scratch"
cl /O2 /MT /nologo /EHsc /std:c++20 /DNDEBUG /DNOMINMAX /arch:AVX2 /I"${include}" /I"$g/stream" /I"$r/vendor/libdeflate" /I"$r/build/_deps/engine_xxhash-src" "$PSScriptRoot/memory.cpp" "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:mem$arm.exe
"@
    $line|Set-Content "$Scratch/mem$arm.cmd" -Encoding ascii
    & "$Scratch/mem$arm.cmd"
    if($LASTEXITCODE){throw 'compile'}
}
