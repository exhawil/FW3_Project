param([string]$Scratch,[string]$Zlib,[string]$Vcvars='C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/VC/Auxiliary/Build/vcvars64.bat')
$ErrorActionPreference='Stop'
$r=(Resolve-Path "$PSScriptRoot/../../../..").Path
$s=$Scratch
$g="$r/AST/Gen3"
$llvm=((Get-Content "$r/build/CMakeCache.txt"|Where-Object {$_ -like 'AST_LLVM_DIR:PATH=*'}) -split '=',2)[1]
$env:TEMP=$env:TMP=$s
$vars=& cmd.exe /d /s /c "call `"$Vcvars`" >nul && set"
if($LASTEXITCODE){throw 'env'}
foreach($line in $vars){if($line -match '^([^=]+)=(.*)$'){[Environment]::SetEnvironmentVariable($Matches[1],$Matches[2],'Process')}}
$z=New-Item -ItemType Directory -Force "$s/z16"
$flags=@('--target=x86_64-pc-windows-msvc','/nologo','/MT','/DNDEBUG','/O2','/clang:-O3','/clang:-march=alderlake','/clang:-flto=full','/Gy','/Gw','/DZSTD_DISABLE_ASM','/DZSTD_LEGACY_SUPPORT=0','/D_CRT_SECURE_NO_WARNINGS',"/I$Zlib","/I$Zlib/compress","/I$Zlib/decompress",'/c')
Push-Location $z.FullName
try{
    $c=Get-ChildItem "$Zlib/common/*.c","$Zlib/compress/*.c","$Zlib/decompress/*.c"
    & "$llvm/clang-cl.exe" @flags @($c.FullName)
    if($LASTEXITCODE){throw 'zstd'}
    & cl.exe /nologo /c /MT /EHsc /O2 /Ob2 /std:c++20 /utf-8 /DNDEBUG /DNOMINMAX /arch:AVX2 "/I$g" "/I$g/stream" "/I$g/io" "/I$r/build/_deps/engine_xxhash-src" "/I$r/vendor/libdeflate" "/I$Zlib" "$PSScriptRoot/common.cpp"
    if($LASTEXITCODE){throw 'driver'}
    $objs=@($c|ForEach-Object {"$z/$($_.BaseName).obj"})
}finally{Pop-Location}
Push-Location "$r/build"
try{
    & "$llvm/ld.lld.exe" -flavor link /nologo /incremental:no '/opt:ref,icf,lldlto=3' "/out:$s/z16.exe" "/implib:$s/z16.lib" /manifest:embed "/manifestinput:$r/src/long-paths.manifest" "$s/archive.obj" "$z/common.obj" "$s/gen1/Release/codec1.lib" @objs fw3.dir/Release/main.obj fw3.dir/Release/conflict.res AST/Gen3/Release/fw3_ast_gen3.lib vendor/miniz/Release/miniz.lib vendor/libdeflate/Release/deflatestatic.lib Release/fw3_ui.lib advapi32.lib ntdll.lib kernel32.lib user32.lib gdi32.lib winspool.lib shell32.lib ole32.lib oleaut32.lib uuid.lib comdlg32.lib
    if($LASTEXITCODE){throw 'link'}
}finally{Pop-Location}
