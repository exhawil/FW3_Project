param(
    [Parameter(Mandatory)][string]$Llvm,
    [Parameter(Mandatory)][string]$Lzbench,
    [Parameter(Mandatory)][string]$Objects,
    [Parameter(Mandatory)][string]$Scratch
)
$ErrorActionPreference='Stop'
$lib=(Resolve-Path "$Lzbench/lz+entropy/zstd/lib").Path
$stock=Get-ChildItem -LiteralPath $Objects -Filter *.obj |
    Where-Object Name -NotIn @('lzbench.obj','rivals.obj','threadpool.obj','zstd_decompress_block.obj','zstd_compress_literals.obj') |
    ForEach-Object FullName
$compress=[IO.File]::ReadAllText("$lib/compress/zstd_compress_literals.c")
$decode=[IO.File]::ReadAllText("$lib/decompress/zstd_decompress_block.c")
$compressAt='    if (disableLiteralCompression)'
$decodeAt='    DEBUGLOG(5, "ZSTD_decodeLiteralsBlock");'
if ($compress.Split([string[]]@($compressAt),[StringSplitOptions]::None).Length -ne 2 -or
    $decode.Split([string[]]@($decodeAt),[StringSplitOptions]::None).Length -ne 2) { throw 'Unrecognized source' }
$encoder=@"
    if (!disableLiteralCompression) {
        extern size_t encodePhrases(void*,size_t,const void*,size_t);
        const size_t result=encodePhrases(dst,dstCapacity,src,srcSize);
        if(result)return result;
    }
"@
$decoder=@"
    if(srcSize>=3 && MEM_readLE24(src)==2){
        extern size_t decodePhrases(const void*,size_t,const BYTE**,size_t*);
        const size_t used=decodePhrases(src,srcSize,&dctx->litPtr,&dctx->litSize);
        RETURN_ERROR_IF(!used || dctx->litSize>dstCapacity || dctx->litSize>ZSTD_blockSizeMax(dctx),corruption_detected,"");
        dctx->litBufferEnd=dctx->litPtr+dctx->litSize;
        dctx->litBufferLocation=ZSTD_not_in_dst;
        return used;
    }
"@
Push-Location $Scratch
try {
    [IO.File]::WriteAllText("$PWD/phrase_encode.c",$compress.Replace($compressAt,$encoder+[Environment]::NewLine+$compressAt))
    [IO.File]::WriteAllText("$PWD/phrase_decode.c",$decode.Replace($decodeAt,$decoder+[Environment]::NewLine+$decodeAt))
    $flags=@('--target=x86_64-pc-windows-msvc','/nologo','/MD','/DNDEBUG','/O2','/clang:-O3','/clang:-march=alderlake','/clang:-flto=full','/Gy','/Gw',"/I$lib", "/I$lib/compress","/I$lib/decompress",'/c')
    & "$Llvm/clang-cl.exe" @flags phrase_encode.c phrase_decode.c
    if ($LASTEXITCODE) { throw 'Hooks failed' }
    & "$Llvm/clang-cl.exe" @flags /std:c++20 /EHsc /DNOMINMAX "$PSScriptRoot/phrasebench.cpp"
    if ($LASTEXITCODE) { throw 'Bench compile failed' }
    & "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /out:phrasebench.exe /incremental:no phrasebench.obj phrase_decode.obj phrase_encode.obj @stock
    if ($LASTEXITCODE) { throw 'Link failed' }
    & .\phrasebench.exe
    if ($LASTEXITCODE) { throw 'Roundtrip failed' }
} finally {
    Pop-Location
}
