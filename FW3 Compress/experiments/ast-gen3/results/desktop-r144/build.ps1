param([Parameter(Mandatory)][string]$Scratch,[int[]]$Arms=@(140,144,145,146,147,148,149),
[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$g="$r/AST/Gen3"
$lab="$PSScriptRoot/../desktop-r135"
$env:TEMP=$env:TMP=$Scratch
foreach($arm in $Arms){
    python "$PSScriptRoot/prepare.py" $Scratch $arm
    if($LASTEXITCODE){throw 'prepare'}
    $dst="$Scratch/v$arm"
    $inc="$dst/stream"
    $src=Get-Content "$lab/../desktop-r132/memory.cpp" -Raw
    $src=$src.Replace('#include "stream.hpp"','#include "encode.hpp"')
    $src=$src.Replace('unpack(data,out,dec);','resident::restore(data.v,y,dec);').Replace('!data.left() && out.pos==y.size() && ','')
    $src=$src.Replace('need(!data.left() && out.pos==x.size() &&','need(')
    $src=$src.Replace('        pack(in,writer,enc);','        writer.pos=resident::compress(x,archive,enc);').Replace('        need(!in.left());','')
    $src|Set-Content "$dst/memory.cpp" -Encoding ascii
    $header=Get-Content "$lab/encode.hpp" -Raw
    if($arm -ne 140){
        $header=$header.Replace('    void charge(', '    Out reservePackets(size_t n){
        need(n<=data.size());
        auto slice=data.first(n);
        data=data.subspan(n);
        return slice;
    }
    void charge(')
    }
    $header|Set-Content "$dst/encode.hpp" -Encoding ascii
    Copy-Item "$PSScriptRoot/system.cpp","$PSScriptRoot/mixed.cpp","$lab/encode-check.cpp","$lab/resident.cpp","$lab/resident.hpp" -Destination $dst
    @"
@echo off
call "$Vcvars" >nul || exit /b 1
cd /d "$dst"
set CL=/O2 /MT /nologo /EHsc /std:c++20 /DNDEBUG /DNOMINMAX /DARM=$arm /arch:AVX2 /I"$inc" /I"$g/stream" /I"$g/experiments/ast-research" /I"$r/vendor/libdeflate" /I"$r/build/_deps/engine_xxhash-src"
cl memory.cpp "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:mem$arm.exe || exit /b 2
cl system.cpp "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:sys$arm.exe || exit /b 5
cl mixed.cpp "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:mix$arm.exe || exit /b 4
cl encode-check.cpp "$r/build/vendor/libdeflate/Release/deflatestatic.lib" /Fe:check$arm.exe || exit /b 3
"@|Set-Content "$dst/build.cmd" -Encoding ascii
    & "$dst/build.cmd"
    if($LASTEXITCODE){throw 'compile'}
}
