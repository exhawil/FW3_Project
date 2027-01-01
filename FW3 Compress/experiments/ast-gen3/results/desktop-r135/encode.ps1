param([string]$Scratch,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3"
python "$PSScriptRoot/encode.py" "$Scratch/v140"
if($LASTEXITCODE){throw "prepare"}
$base=Get-Content "$PSScriptRoot/../desktop-r132/memory.cpp" -Raw
foreach($arm in 140){
    $inc=if($arm -eq 134){"$Scratch/v134/stream"}else{"$Scratch/v140/stream"}
    $src=$base
    if($arm -eq 140){
        $src=$src.Replace('#include "stream.hpp"','#include "encode.hpp"')
        $src=$src.Replace('unpack(data,out,dec);','resident::restore(data.v,y,dec);').Replace('!data.left() && out.pos==y.size() && ','')
        $src=$src.Replace('need(!data.left() && out.pos==x.size() &&','need(')
    }
    $src=$src.Replace('        pack(in,writer,enc);','        writer.pos=resident::compress(x,archive,enc);').Replace('        need(!in.left());','')
    $src|Set-Content "$Scratch/m$arm.cpp" -Encoding ascii
    $line=@"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$Scratch"
cl /O2 /MT /nologo /EHsc /std:c++20 /DNDEBUG /DNOMINMAX /arch:AVX2 /I"$inc" /I"$g/stream" /I"$PSScriptRoot" /I"$r/vendor/libdeflate" /I"$r/build/_deps/engine_xxhash-src" "m$arm.cpp" "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:mem$arm.exe
"@
    $line|Set-Content "$Scratch/mem$arm.cmd" -Encoding ascii
    & "$Scratch/mem$arm.cmd"
    if($LASTEXITCODE){throw 'compile'}
}
