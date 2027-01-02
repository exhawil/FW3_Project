param([Parameter(Mandatory)][string]$Scratch,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$repo=(Resolve-Path "$PSScriptRoot/../../..").Path
$lab=(New-Item -ItemType Directory $Scratch).FullName
$env:TMP=$env:TEMP=$lab
$static="$repo/build/vendor/libdeflate/Release/deflatestatic.lib"
if(!(Test-Path $static)){throw 'Build the Release static library first'}
git -C $repo archive --format=tar --output="$lab/library.tar" bdec714 -- vendor/libdeflate
if($LASTEXITCODE){throw 'archive'}
tar -xf "$lab/library.tar" -C $lab
if($LASTEXITCODE){throw 'unpack'}
$e=$PSScriptRoot
$bin=$lab
$vc=$Vcvars
$flags=''
Push-Location $lab
try{
 Copy-Item vendor/libdeflate/lib/deflate_compress.c base.c
 foreach($name in 'base','meter','final','fallback'){
    if($name -eq 'meter'){python "$e/profile.py";if($LASTEXITCODE){throw 'profile'}}
    if($name -eq 'final'){Copy-Item "$repo/vendor/libdeflate/lib/deflate_compress.c","$repo/vendor/libdeflate/lib/fw3_tagged.h" vendor/libdeflate/lib}
    if($name -eq 'fallback'){
        $p=(Resolve-Path vendor/libdeflate/lib/deflate_compress.c).Path
        [IO.File]::WriteAllText($p,[IO.File]::ReadAllText($p).Replace('HAVE_AVX2(get_x86_cpu_features())','0'))
    }
$env:TEMP=$env:TMP=$lab
$static="$repo/build/vendor/libdeflate/Release/deflatestatic.lib"
@"
@echo off
call "$vc" >nul || exit /b 1
cd /d "$lab" || exit /b 1
if not exist "$bin/bench.exe" cl /nologo /O2 /MT /DNDEBUG /EHsc /std:c++20 /Ivendor/libdeflate "$e/bench.cpp" "$static" /Fe:"$bin/bench.exe" || exit /b 1
cl /nologo /O2 /MT /DNDEBUG /LD $flags /Ivendor/libdeflate vendor/libdeflate/lib/deflate_compress.c "$static" /Fe:"$bin/$name.dll" /link /export:fw3_deflate_chunk /export:libdeflate_alloc_compressor /export:libdeflate_free_compressor /implib:$name.lib || exit /b 2
"@|Set-Content "$lab/build.cmd" -Encoding ascii
& "$lab/build.cmd"
if($LASTEXITCODE){throw 'compile'}
 }
 python "$e/verify.py" "$bin/base.dll" "$bin/final.dll" "$bin/fallback.dll"
 if($LASTEXITCODE){throw 'verification'}
}finally{Pop-Location}
