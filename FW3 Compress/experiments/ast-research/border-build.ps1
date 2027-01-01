# Isolated suffix-stream study. No writes into the pinned dependency tree.
param([string]$Llvm,[string]$Lzbench,[string]$Objects,[string]$Scratch)
$ErrorActionPreference='Stop'
$lib="$Lzbench/lz+entropy/zstd/lib"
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
$inputs=@(Get-ChildItem -LiteralPath $Objects -Filter *.obj |Where-Object Name -NotIn @(
 'lzbench.obj','rivals.obj','threadpool.obj','zstd_fast.obj','zstd_preSplit.obj','zstd_decompress_block.obj','zstd_compress.obj')|ForEach-Object FullName)
if($inputs.Count -ne 24){throw 'expected 24 stock objects'}
Push-Location $Scratch
try{
    & "$PSScriptRoot/decode-lab.ps1" $Llvm $Lzbench $Objects $Scratch 15 15 -ObjectOnly
    $s=Read-BorderText 'decode15.c'
    $e=Get-BorderText $s "FORCE_NOINLINE`nZSTD_ALLOW_POINTER_OVERFLOW_ATTR`nsize_t ZSTD_execSequenceEnd(" '/* ZSTD_execSequenceEndSplitLitBuffer'
    $f=Get-BorderText $s "HINT_INLINE`nZSTD_ALLOW_POINTER_OVERFLOW_ATTR`nsize_t ZSTD_execSequence(" "HINT_INLINE`nZSTD_ALLOW_POINTER_OVERFLOW_ATTR`nsize_t ZSTD_execSequenceSplitLitBuffer("
    $exec=($e+$f).Replace('ZSTD_execSequence','borderExec')
    $exec=Edit-BorderText $exec 'const BYTE* const dictEnd)' 'const BYTE* const dictEnd,const BYTE** side,const BYTE* sideEnd)' 2
    $exec=Edit-BorderText $exec 'prefixStart, virtualStart, dictEnd);' 'prefixStart, virtualStart, dictEnd,side,sideEnd);'
    $exec=Edit-BorderText $exec '*litPtr + sequence.litLength;' '*litPtr + (sequence.litLength - (sequence.litLength!=0));' 2
    $exec=Edit-BorderText $exec 'sequence.litLength > (size_t)(litLimit - *litPtr)' 'sequence.litLength-(sequence.litLength!=0) > (size_t)(litLimit - *litPtr)'
    $exec=Edit-BorderText $exec '    op = oLitEnd;' @'
    if(sequence.litLength){
        RETURN_ERROR_IF(*side==sideEnd,corruption_detected,"side underflow");
        oLitEnd[-1]=*(*side)++;
    }
    op = oLitEnd;
'@ 2
    $body=Get-BorderText $s "FORCE_INLINE_TEMPLATE size_t`nDONT_VECTORIZE`nZSTD_decompressSequences_body(" "static size_t`nZSTD_decompressSequences_default("
    $alt=$body.Replace('ZSTD_decompressSequences_body','borderSequences').Replace('ZSTD_execSequence(','borderExec(')
    $alt=Edit-BorderText $alt 'const BYTE* litPtr = dctx->litPtr;' 'const BYTE* litPtr = dctx->litPtr; const BYTE* side=borderSide; const BYTE* const sideEnd=side+borderCount;'
    $alt=Edit-BorderText $alt 'prefixStart, vBase, dictEnd);' 'prefixStart, vBase, dictEnd,&side,sideEnd);' 2
    $alt=Edit-BorderText $alt '/* last literal segment */' 'RETURN_ERROR_IF(side!=sideEnd,corruption_detected,"unused side"); /* last literal segment */'
    $extra=''
    $choose=''
    if($env:CL -match 'BORDER_DIRECT'){
        $patch=Get-BorderText $exec '    if(sequence.litLength){' '    op = oLitEnd;'
        foreach($kernel in 1..6){
            $code=switch($kernel){
                1 {@'
    {
        const size_t has=sequence.litLength!=0;
        const BYTE* const next=*side+has;
        RETURN_ERROR_IF(next>sideEnd,corruption_detected,"missing side");
        /* With no literals, the pending match replaces the store. */
        op[sequence.litLength-has]=**side;
        *side=next;
    }
'@}
                2 {@'
    {
        const size_t has=sequence.litLength!=0;
        const BYTE* const next=*side+has;
        RETURN_ERROR_IF(next>sideEnd,corruption_detected,"missing side");
        if(has)oLitEnd[-1]=**side;
        *side=next;
    }
'@}
                3 {@'
    {
        const size_t has=sequence.litLength!=0;
        const BYTE* const next=*side+has;
        /* Defer exhaustion until the end of this sequence. Never advance
           the cursor on error or read past its extra sentinel byte. */
        BYTE const byte=**side;
        op[sequence.litLength-has]=byte;
        RETURN_ERROR_IF(next>sideEnd,corruption_detected,"missing side");
        *side=next;
    }
'@}
            }
            $nextBody=$alt
            if($kernel -ge 4){
                # One side byte at most per command. Bound and initialize the
                # entire reachable range, then demand exact consumption.
                $start='const BYTE* const sideEnd=side+borderCount;'
                $nextBody=Edit-BorderText $alt $start ($start+@'
    RETURN_ERROR_IF((unsigned)nbSeq>43690 || (size_t)nbSeq<borderCount,corruption_detected,"impossible side size");
    ZSTD_memset(borderSide+borderCount,0,(size_t)nbSeq-borderCount);
'@)
                $code=@'
    {
        size_t const has=sequence.litLength!=0;
        op[sequence.litLength-has]=**side;
        *side+=has;
    }
'@
            }
            $copy=Edit-BorderText $exec $patch ($code+"`n") 2
            if($kernel -eq 5){
                # On a one-byte literal run the side byte covers the complete
                # run. The normal fast copy is speculative even for ll==0.
                $copy=Edit-BorderText $copy 'ZSTD_copy16(op, (*litPtr));' 'if(sequence.litLength>1)ZSTD_copy16(op, (*litPtr));'
            }
            if($kernel -eq 6){
                # Available before reading variable length extra bits.
                $nextBody=Edit-BorderText $nextBody 'seq_t const sequence = astRead(&seqState,isLongOffset,nbSeq==1,15);' @'
            size_t const present=seqState.stateLL.table[seqState.stateLL.state].baseValue!=0;
            seq_t const sequence = astRead(&seqState,isLongOffset,nbSeq==1,15);
'@
                $nextBody=Edit-BorderText $nextBody 'seq_t const sequence = ZSTD_decodeSequence(&seqState, isLongOffset, nbSeq==1);' 'size_t const present=seqState.stateLL.table[seqState.stateLL.state].baseValue!=0; seq_t const sequence = ZSTD_decodeSequence(&seqState, isLongOffset, nbSeq==1);'
                $nextBody=$nextBody.Replace('&side,sideEnd);','&side,sideEnd,present);')
                $copy=$copy.Replace('const BYTE* sideEnd)','const BYTE* sideEnd,size_t present)').Replace('dictEnd,side,sideEnd);','dictEnd,side,sideEnd,present);').Replace('sequence.litLength!=0','present')
            }
            $extra+=($copy+$nextBody).Replace('borderExec',"borderExec$kernel").Replace('borderSequences',"borderSequences$kernel")
            $choose+="if(borderMode==$($kernel+2))return borderSequences$kernel(dctx,dst,dstCapacity,ip,srcSize,nbSeq,isLongOffset);`n"
        }
    }
    $s=Edit-BorderText $s $body ($body+"#include ""border-decode.inc""`n"+$exec+$alt+$extra)
    $s=Edit-BorderText $s 'size_t const litCSize = ZSTD_decodeLiteralsBlock(' 'size_t const litCSize = borderMode?borderBlock(dctx,src,srcSize):ZSTD_decodeLiteralsBlock('
    $k='/* If we could potentially have long offsets, or we might want to use the prefetch decoder,'
    $s=Edit-BorderText $s $k ($choose+'if(borderMode>=2)return borderSequences(dctx,dst,dstCapacity,ip,srcSize,nbSeq,isLongOffset);'+$k)
    Save-BorderFile border-dec.c $s
    $c=Read-BorderText $enc
    $k='/* ZSTD_entropyCompressSeqStore_internal():'
    $c=Edit-BorderText $c $k ("#include ""border-encode.inc""`n"+$k)
    $c=Edit-BorderText $c 'ssPtr->lit = ssPtr->litStart;' 'borderCount=0; ssPtr->lit = ssPtr->litStart;'
    $k='    /* Compress literals */'
    $idx=$c.IndexOf($k,$c.IndexOf('/* ZSTD_entropyCompressSeqStore_internal():'))
    if($idx -lt 0){throw 'literal hook'}
    $c=$c.Insert($idx,@'
    if(borderMode){
        size_t const n=borderCode(op,dstCapacity,literals,litSize,entropyWorkspace,entropyWkspSize);
        size_t m;
        FORWARD_IF_ERROR(n,"main literals");
        op+=n;
        m=borderCode(op,dstCapacity-n,borderSide,borderCount,entropyWorkspace,entropyWkspSize);
        FORWARD_IF_ERROR(m,"suffixes");
        op+=m;
        nextEntropy->huf.repeatMode=HUF_repeat_none;
    }else
'@)
    Save-BorderFile border-enc.c $c
    $pair=Read-BorderText "$PSScriptRoot/paired.cpp"
    $pair=Edit-BorderText $pair '#include "weave.hpp"' "#include ""border-store.inc""`n#include ""weave.hpp"""
    Save-BorderFile border-pair.cpp $pair
    $bridge=Read-BorderText "$PSScriptRoot/dispatch.c"
    Save-BorderFile border-dispatch.c $bridge
    $gate=Read-BorderText "$PSScriptRoot/gate.cpp"
    $gate=$gate.Replace('FWEXPORT int64_t ac(', 'static int64_t baseCompress(').Replace('FWEXPORT int64_t ad(', 'static int64_t baseRestore(')
    Save-BorderFile border-gate.cpp ($gate+"`n#include ""border-gate.inc""")
    $common=@('--target=x86_64-pc-windows-msvc','/nologo','/MD','/DNDEBUG','/O2','/clang:-O3','/clang:-march=alderlake','/clang:-flto=full','/Gy','/Gw','/DLAB_SEGMENTS','/DLAB_WALK','/DWALK_FIXED=654','/I.',"/I$PSScriptRoot","/I$lib",'/c')
    foreach($item in @('border-enc','border-dec','border-dispatch','border-pair','border-gate')){
        if($item -eq 'border-pair' -or $item -eq 'border-gate'){
            & "$Llvm/clang-cl.exe" @common /std:c++20 /EHsc /DNOMINMAX /DSEALED_GATE /DFUSED_GATE /DSTREAM_GATE /DSHORT_PARSER=573 "/I$PSScriptRoot/../../build/_deps/engine_xxhash-src" "$item.cpp"
        }else{
            & "$Llvm/clang-cl.exe" @common "/I$lib/compress" "/I$lib/decompress" "$item.c"
        }
        if($LASTEXITCODE){throw "compile $item"}
    }
    & "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll /out:border.dll /incremental:no border-gate.obj border-enc.obj border-dec.obj border-pair.obj border-dispatch.obj @inputs
    if($LASTEXITCODE){throw 'link'}
}finally{Pop-Location}
