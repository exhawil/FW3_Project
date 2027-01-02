# Isolated literal token study. No writes into the pinned dependency tree.
param([string]$Llvm,[string]$Lzbench,[string]$Objects,[string]$Scratch,[string]$GenerateFrom)
$ErrorActionPreference='Stop'
$lib="$Lzbench/lz+entropy/zstd/lib"
if($GenerateFrom){$lib=$GenerateFrom}
$enc="$lib/compress/zstd_compress.c"
if((Get-FileHash $enc).Hash -ne '2631112B3D7AE2112AF9342F649A25B8ECE326967AC26C1290BB74FB6474A413'){throw 'encoder version'}
function Edit-BorderText([string]$s,[string]$a,[string]$b,[int]$n=1){
    if(([regex]::Matches($s,[regex]::Escape($a))).Count -ne $n){throw "unexpected occurrence count $a"}
    return $s.Replace($a,$b)
}
function Get-BorderText([string]$s,[string]$start,[string]$stop){
    $at=$s.IndexOf($start)
    if($at -lt 0){throw "start $start"}
    $end=$s.IndexOf($stop,$at+$start.Length)
    if($end -lt 0){throw "stop $stop"}
    return $s.Substring($at,$end-$at)
}
function Read-BorderText([string]$file){return (Get-Content $file -Raw).Replace([string][char]13,'')}
function Save-BorderFile([string]$file,[string]$body){Set-Content -LiteralPath $file -Value $body -Encoding ascii}
if(!$GenerateFrom){
$inputs=@(Get-ChildItem -LiteralPath $Objects -Filter *.obj |Where-Object Name -NotIn @(
 'lzbench.obj','rivals.obj','threadpool.obj','zstd_fast.obj','zstd_preSplit.obj','zstd_decompress_block.obj','zstd_compress.obj')|ForEach-Object FullName)
if($inputs.Count -ne 24){throw 'expected 24 stock objects'}
}
Push-Location $Scratch
try{
    & "$PSScriptRoot/decode-lab.ps1" $Llvm $Lzbench $Objects $Scratch 15 15 -ObjectOnly -GenerateFrom $GenerateFrom
    $s=Read-BorderText 'decode15.c'
    $prefix=Get-BorderText (Read-BorderText "$PSScriptRoot/border-decode.inc") 'static size_t borderOpen(' 'static size_t borderBlock('
    $s=$s.Insert($s.IndexOf('} seq_t;')+8,("`n"+$prefix+"`n"+'#include "duo-decode.inc"'+"`n"))
    $s=Edit-BorderText $s 'size_t const litCSize = ZSTD_decodeLiteralsBlock(' 'size_t const litCSize = duoIsPrivate(src,srcSize)?duoRead(dctx,src,srcSize):ZSTD_decodeLiteralsBlock('
    if($env:CL -match '/DCMD_NATIVE'){
        $s=Edit-BorderText $s '    /* Build Decoding Tables */' @'
    if(duoMode==4) {
        extern size_t commandRead(BYTE*,size_t,size_t,const BYTE*,size_t,const BYTE*,size_t);
        size_t z;
        RETURN_ERROR_IF(!dst || dctx->litBufferLocation==ZSTD_split || !dctx->prefixStart,corruption_detected,"cmd");
        z=commandRead((BYTE*)dst,MIN(dstCapacity,ZSTD_blockSizeMax(dctx)),
            (size_t)((const BYTE*)dst-(const BYTE*)dctx->prefixStart),ip,srcSize,dctx->litPtr,dctx->litSize);
        RETURN_ERROR_IF(z>dstCapacity || z>ZSTD_blockSizeMax(dctx),corruption_detected,"cmd");
        return z;
    }
    /* Build Decoding Tables */
'@
    }
    $needle='    /* Decode literals section */'
    $pre=@"
    if(duoMode==4 && srcSize>=3 && MEM_readLE24(src)==0xfffffcu){
        extern size_t decode976(BYTE*,size_t,const BYTE*,size_t);
        size_t const n=decode976((BYTE*)dst,MIN(dstCapacity,ZSTD_blockSizeMax(dctx)),ip,srcSize);
        RETURN_ERROR_IF(!n,corruption_detected,"bit lanes");
        return n;
    }
"@
    $s=Edit-BorderText $s $needle ($pre+[char]10+$needle)
    Save-BorderFile duo-dec.c $s
    $c=Read-BorderText $enc
    $k='/* ZSTD_entropyCompressSeqStore_internal():'
    $prefix=(Read-BorderText "$PSScriptRoot/border-encode.inc")
    $prefix=$prefix.Substring($prefix.IndexOf('static size_t borderCode('))
    $c=Edit-BorderText $c $k ($prefix+"`n"+'#include "duo-encode.inc"'+"`n"+$k)
    $idx=$c.IndexOf('    /* Compress literals */',$c.IndexOf($k))
    if($idx -lt 0){throw 'literal hook'}
    $c=$c.Insert($idx,@'
    if(duoMode
#ifdef WIDE_HYBRID
        && (duoMode!=4 || useWideBlock(litSize))
#endif
    ){
        size_t const n=duoWrite(op,dstCapacity,literals,litSize,entropyWorkspace,entropyWkspSize);
        FORWARD_IF_ERROR(n,"duo");
        op+=n;
        nextEntropy->huf.repeatMode=HUF_repeat_none;
    }else
'@)
    $more=@()
    if($env:CL -match '/DCMD_NATIVE'){
        $c=Edit-BorderText $c $k ("static __declspec(thread) const SeqStore_t* commandStore;`nstatic __declspec(thread) const U32* commandHistory;`n"+$k)
        $c=Edit-BorderText $c '    /* Sequences Header */' @'
    if(duoMode==4) {
        extern size_t commandWrite(BYTE*,size_t,const SeqStore_t*,const U32*);
        size_t z;
        RETURN_ERROR_IF(commandStore!=seqStorePtr || !commandHistory,GENERIC,"command state");
        z=commandWrite(op,(size_t)(oend-op),seqStorePtr,commandHistory);
        RETURN_ERROR_IF(z>(size_t)(oend-op),dstSize_tooSmall,"command size");
        return (size_t)(op-ostart)+z;
    }
    /* Sequences Header */
'@
        $c=Edit-BorderText $c '    cSize = ZSTD_entropyCompressSeqStore(&zc->seqStore,' @'
    commandStore=&zc->seqStore;
    commandHistory=zc->blockState.prevCBlock->rep;
    cSize = ZSTD_entropyCompressSeqStore(&zc->seqStore,
'@
        $c=Edit-BorderText $c "    if (frame &&`n" "    commandStore=NULL; commandHistory=NULL;`n    if (frame &&`n"
        # Private command tables can exceed the stock 25-byte probe
        # threshold even for a single constant run. Retain the full RLE
        # test, the first block exception and the standard cutoff.
        $c=Edit-BorderText $c '        cSize < rleMaxLength &&' '        cSize < (duoMode==4 ? 128U : rleMaxLength) &&'
        if($env:CL -match '/DLINK_SLOT'){
            $c=Edit-BorderText $c '    DEBUGLOG(5, "ZSTD_buildSeqStore (srcSize=%zu)", srcSize);' @'
    if(duoMode==4){
        extern void resetTape(void);
        resetTape();
    }
'@
            $c=Edit-BorderText $c '    {   size_t const numSequences = (size_t)(seqStorePtr->sequences - seqStorePtr->sequencesStart);' @'
    {   extern size_t tapeCount(const SeqStore_t*);
        size_t const numSequences = duoMode==4?tapeCount(seqStorePtr):(size_t)(seqStorePtr->sequences - seqStorePtr->sequencesStart);
'@
        }
        if($env:CL -match '/DLINK_LITERALS'){
            $segment=Get-BorderText $c 'ZSTD_compressBlock_internal(ZSTD_CCtx* zc,' '    commandStore=NULL; commandHistory=NULL;'
            $changed=Edit-BorderText $segment '    {   const size_t bss = ZSTD_buildSeqStore(zc, src, srcSize);' @'
    BYTE* const original = zc->seqStore.litStart;
    int const landing = duoMode==4 && !zc->seqCollector.collectSequences &&
                        useWideBlock(srcSize) && srcSize<=131072 &&
                        dstCapacity >= srcSize+3+WILDCOPY_OVERLENGTH;
    const BYTE* staged = original;
    {   size_t bss;
        if(landing)zc->seqStore.litStart=op+3;
        bss=ZSTD_buildSeqStore(zc,src,srcSize);
        if(landing){
            size_t const length=bss==ZSTDbss_compress?(size_t)(zc->seqStore.lit-(op+3)):0;
            zc->seqStore.litStart=original;
            zc->seqStore.lit=original+length;
            if(useWideBlock(length))staged=op+3;
            else if(length)ZSTD_memcpy(original,op+3,length);
        }
'@
            $tail=Get-BorderText $changed '    cSize = ZSTD_entropyCompressSeqStore(&zc->seqStore,' '            zc->tmpWorkspace, zc->tmpWkspSize'
            $changed=Edit-BorderText $changed $tail (@'
    cSize = ZSTD_entropyCompressSeqStore_wExtLitBuffer(
            dst,dstCapacity,staged,(size_t)(zc->seqStore.lit-original),srcSize,&zc->seqStore,
            &zc->blockState.prevCBlock->entropy, &zc->blockState.nextCBlock->entropy,
            &zc->appliedParams,
'@ + "`n")
            $c=Edit-BorderText $c $segment $changed
        }
        if($env:CL -match '/DLINK_AUDIT'){
            $c=Edit-BorderText $c '    if (!ZSTD_isError(cSize) && cSize > 1) {' @'
    if(duoMode==4 && !ZSTD_isError(cSize)){
        extern void linkOutcome(const SeqStore_t*,size_t);
        linkOutcome(&zc->seqStore,cSize);
    }
    if (!ZSTD_isError(cSize) && cSize > 1) {
'@
        }
        Save-BorderFile cmd-native.cpp (Read-BorderText "$PSScriptRoot/cmd-native.cpp")
        $more=@('cmd-native.obj')
    }
    Save-BorderFile duo-enc.c $c
    Save-BorderFile duo-pair.cpp (Read-BorderText "$PSScriptRoot/paired.cpp")
    $bridge=Read-BorderText "$PSScriptRoot/dispatch.c"
    Save-BorderFile duo-dispatch.c $bridge
    $gate=Read-BorderText "$PSScriptRoot/gate.cpp"
    $gate=$gate.Replace('FWEXPORT int64_t ac(', 'static int64_t baseCompress(').Replace('FWEXPORT int64_t ad(', 'static int64_t baseRestore(')
    Save-BorderFile duo-gate.cpp ($gate+"`n#include ""duo-gate.inc""")
    if($GenerateFrom){return}
    $common=@('--target=x86_64-pc-windows-msvc','/nologo','/MD','/DNDEBUG','/O2','/clang:-O3','/clang:-march=alderlake','/clang:-flto=full','/Gy','/Gw','/DLAB_SEGMENTS','/DLAB_WALK','/DWALK_FIXED=654','/I.',"/I$PSScriptRoot","/I$lib",'/c')
    foreach($item in (@('duo-enc','duo-dec','duo-dispatch','duo-pair','duo-gate')+@($more|ForEach-Object {$_ -replace '\.obj$',''}))){
        if($item -in @('duo-pair','duo-gate','cmd-native')){
            & "$Llvm/clang-cl.exe" @common /std:c++20 /EHsc /DNOMINMAX /DSEALED_GATE /DFUSED_GATE /DSTREAM_GATE /DSHORT_PARSER=573 "/I$PSScriptRoot/../../build/_deps/engine_xxhash-src" "$item.cpp"
        }else{
            & "$Llvm/clang-cl.exe" @common "/I$lib/compress" "/I$lib/decompress" "$item.c"
        }
        if($LASTEXITCODE){throw "compile $item"}
    }
    if($env:CL -match '/DSEPARATE_SPARSE'){
        & "$Llvm/clang-cl.exe" @common /clang:-fno-lto /std:c++20 /EHsc /DNOMINMAX "/I$PSScriptRoot/../../build/_deps/engine_xxhash-src" "$PSScriptRoot/sparse-kernel.cpp"
        if($LASTEXITCODE){throw 'compile sparse kernel'}
        $more+=@('sparse-kernel.obj')
    }
    & "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll /out:duo.dll /incremental:no duo-gate.obj duo-enc.obj duo-dec.obj duo-pair.obj duo-dispatch.obj @more @inputs
    if($LASTEXITCODE){throw 'link'}
}finally{Pop-Location}
