param([string]$Out,[string]$Llvm,[string]$Vcvars,[string]$Xxh)
$ErrorActionPreference='Stop'
$root=(Resolve-Path "$PSScriptRoot/../..").Path
$lab="$root/experiments/ast-research"
$lib="$root/vendor/ast1989/lib"
if(!(Test-Path $lib)){$lib=(Resolve-Path "$root/../../vendor/ast1989/lib").Path}
$work=Join-Path $Out 'duo-objects'
New-Item -ItemType Directory -Force $work | Out-Null
# CMake's Visual Studio generator need not inherit a developer shell.
if(!$env:VCToolsInstallDir){
    $vars=& cmd.exe /d /s /c "call `"$Vcvars`" >nul && set"
    if($LASTEXITCODE){throw 'MSVC environment'}
    foreach($line in $vars){
        if($line -match '^([^=]+)=(.*)$'){[Environment]::SetEnvironmentVariable($Matches[1],$Matches[2],'Process')}
    }
}
$env:CL='/DDUO_KERNELS /DDUO_WIDE /DWIDE_SCAN /DWIDE_TABLES /DWIDE_LAZY /DWIDE_POLICY /DWIDE_HYBRID /DWIDE_DEFER /DWIDE_SPREAD /DWIDE_FIXED=7 /DWIDE_LEAN /DCMD_NATIVE /DCMD_INLINE /DCMD_FUSE /DCMD_RATE /DCMD_RANK /DCMD_SHARED /DCMD_EXEC=22 /DJOIN_DIRECT /DCMD_SPAN=691 /DCMD_PULSE=104358020 /DCMD_STAGE=644 /DCMD_FOLD=3 /DEXTEND_SLOT=10 /DREADER_FIXED=3 /DLITERAL_PLAN /DLITERAL_MARK /DLITERAL_FRAME=5 /DRESEARCH_CLUSTER /DRESEARCH_GAP_FIXED /DLITERAL_LAZY /DLITERAL_COMPARE /DLINK_SLOT=2 /DLINK_ALL /DLINK_TICKET=23 /DCMD_TIER=10 /DLINK_LITERALS /DCMD_LADDER=11 /DWIDE_PHRASE=5 /DWIDE_STRIDE /DWIDE_COMPACT /DROUTE_SLOT=179 /DMISS_PHASE /DMISS_ALIGN /DSCOUT_SLOT /DSCOUT_TEXT /DMISS_VARIANTS /DWIDE_IMPL=19'
& "$lab/duo-build.ps1" -Scratch $work -GenerateFrom $lib
Push-Location $work
try{
    $argsCommon=@('--target=x86_64-pc-windows-msvc','/nologo','/MT','/DNDEBUG','/O2','/clang:-O3',
      '/clang:-march=x86-64-v3','/clang:-flto=full','/Gy','/Gw','/DLAB_SEGMENTS','/DLAB_WALK',
      '/DWALK_FIXED=654','/DZSTD_DISABLE_ASM','/DZSTD_LEGACY_SUPPORT=0','/D_CRT_SECURE_NO_WARNINGS',
      '/I.',"/I$PSScriptRoot","/I$lab","/I$lib","/I$lib/compress","/I$lib/decompress","/I$Xxh",'/c')
    $stock=@(Get-ChildItem "$lib/common/*.c","$lib/compress/*.c","$lib/decompress/*.c" |
        Where-Object BaseName -NotIn 'zstd_fast','zstd_preSplit','zstd_decompress_block','zstd_compress' |
        ForEach-Object FullName)
    $c=$stock+@('duo-enc.c','duo-dec.c','duo-dispatch.c')
    $cpp=@('duo-pair.cpp','cmd-native.cpp',"$PSScriptRoot/duo-api.cpp")
    & "$Llvm/clang-cl.exe" @argsCommon @c
    if($LASTEXITCODE){throw 'AST C build'}
    & "$Llvm/clang-cl.exe" @argsCommon /std:c++20 /EHsc /DNOMINMAX /DSEALED_GATE /DFUSED_GATE /DSTREAM_GATE /DSHORT_PARSER=573 @cpp
    if($LASTEXITCODE){throw 'AST C++ build'}
    $objs=@(($c+$cpp)|ForEach-Object {[IO.Path]::GetFileNameWithoutExtension($_)+'.obj'})
    & "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll /out:FW3Ast.dll /incremental:no @objs
    if($LASTEXITCODE){throw 'AST link'}
    Copy-Item FW3Ast.dll $Out -Force
}finally{Pop-Location}
