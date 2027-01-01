# x64 lab only. Reuse the complete encoder objects from g1228.cmd.
param([string]$Llvm,[string]$Lzbench,[string]$Objects,[string]$Scratch,
      [int]$Run,[int]$Mode=-1,[switch]$ObjectOnly,[switch]$Retained,[string]$GenerateFrom)
$ErrorActionPreference='Stop'
$lib="$Lzbench/lz+entropy/zstd/lib"
if($GenerateFrom){$lib=$GenerateFrom}
$file="$lib/decompress/zstd_decompress_block.c"
if((Get-FileHash $file).Hash -ne 'C6E34030F071F774A9A5A319603E1AD5B6090BC42C2BDEC21DC376CB8D99C647'){throw 'Review decoder version'}
$source=Get-Content -Raw -LiteralPath $file
$body=$source.IndexOf('ZSTD_decompressSequences_body(ZSTD_DCtx* dctx,')
$start=$source.IndexOf('for ( ; nbSeq ; nbSeq--) {',$body)
$end=$source.IndexOf('/* check if reached exact end */',$start)
if($body -lt 0 -or $start -lt $body -or $end -le $start){throw 'Loop missing'}
$before=$source.Substring(0,$start)
$loop=$source.Substring($start,$end-$start)
$after=$source.Substring($end)
$insert=$before.IndexOf('} seq_t;')+'} seq_t;'.Length
if($Mode -eq -1){
    $before=$before.Insert($insert,(Get-Content "$PSScriptRoot/decode-meter.inc" -Raw))
    $loop=Get-Content "$PSScriptRoot/decode-split.inc" -Raw
    $after=$after.Replace('return ZSTD_decompressSequencesSplitLitBuffer(dctx, dst, dstCapacity, ip, srcSize, nbSeq, isLongOffset);','{ tally[16]+=nbSeq; return ZSTD_decompressSequencesSplitLitBuffer(dctx, dst, dstCapacity, ip, srcSize, nbSeq, isLongOffset); }')
    $after=$after.Replace('return ZSTD_decompressSequencesLong(dctx, dst, dstCapacity, ip, srcSize, nbSeq, isLongOffset);','{ tally[17]+=nbSeq; return ZSTD_decompressSequencesLong(dctx, dst, dstCapacity, ip, srcSize, nbSeq, isLongOffset); }')
}elseif($Mode -ge 1){
    $pos=$before.IndexOf('#if defined(FUZZING_BUILD_MODE_UNSAFE_FOR_PRODUCTION)',$before.IndexOf('ZSTD_decodeSequence(seqState_t*'))
    if($pos -lt 0 -or $pos -ge $body){throw 'Reader anchor missing'}
    $header=Get-Content "$PSScriptRoot/decode-fast.inc" -Raw
    if($Mode -eq 2){$header=$header.Replace('activeLoop=mode;', 'activeLoop=mode?mode+8:0;')}
    if($Mode -gt 2){$header="#define AST_FIXED_LOOP $Mode"+[Environment]::NewLine+$header}
    $before=$before.Insert($pos,$header+[Environment]::NewLine)
    $call='ZSTD_decodeSequence(&seqState, isLongOffset, nbSeq==1)'
    if(!$loop.Contains($call)){throw 'Missing read'}
    $first=if($Mode -eq 1){1}elseif($Mode -eq 2){9}else{$Mode}
    $last=if($Mode -le 2){$first+7}else{$Mode}
    $variants=for($i=$first;$i -le $last;++$i){
        $reader=if($i -ge 6 -and $i -le 8){2}else{$i}
        $work=$loop.Replace($call,"astRead(&seqState,isLongOffset,nbSeq==1,$reader)")
        if($i -ge 6 -and $i -le 8){
            $add=if($i -eq 6){'if(sequence.offset <= (size_t)(op-prefixStart)+sequence.litLength && sequence.litLength <= (size_t)(oend-op)) PREFETCH_L1(op+sequence.litLength-sequence.offset);'}
                 elseif($i -eq 7){'if(sequence.offset <= (size_t)(op-prefixStart)) PREFETCH_L1(op-sequence.offset);'}
                 else{'if(sequence.offset >= 32768 && sequence.offset <= (size_t)(op-prefixStart)) PREFETCH_L1(op-sequence.offset);'}
            $work=$work.Replace('size_t const oneSeqSize =',"$add size_t const oneSeqSize =")
        }
        "case $i : { $work } break;"
    }
    $loop="switch(activeLoop){ $variants default:{ $loop } break; }"
}
$source=$before+$loop+[Environment]::NewLine+$after
if($Retained){
    if($Mode -ne 0){throw 'Observe stock decoding only'}
    $source=$source.Insert($insert,@'

typedef void (*Emit)(void*,size_t,size_t,size_t);
static Emit emit;
__declspec(dllexport) void traceSet(Emit f){emit=f;}

'@)
    $source=$source.Replace('    return seq;', '    if(emit) emit(NULL,seq.litLength,seq.matchLength,seq.offset); return seq;')
    $source=$source.Replace('        ip += litCSize;', '        if(emit) emit(dst,dctx->litSize,litCSize,srcSize-litCSize); ip += litCSize;')
}
if($GenerateFrom){
    Set-Content -LiteralPath "$Scratch/decode$Run.c" -Value $source -Encoding ascii
    return
}
$inputs=@(Get-ChildItem -LiteralPath $Objects -Filter *.obj |
    Where-Object Name -NotIn @('lzbench.obj','rivals.obj','threadpool.obj','zstd_fast.obj','zstd_preSplit.obj','zstd_decompress_block.obj') |
    ForEach-Object FullName)
if($inputs.Count -ne 25){throw 'Codec objects missing'}
Push-Location -LiteralPath $Scratch
try{
    Set-Content -LiteralPath "decode$Run.c" -Value $source -Encoding ascii
    & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc /nologo /MD /DNDEBUG /O2 /clang:-O3 /clang:-march=alderlake /clang:-flto=full /Gy /Gw "/I$lib" "/I$lib/decompress" /c "decode$Run.c"
    if($LASTEXITCODE){throw 'Decoder compile'}
    if($ObjectOnly){return}
    & "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll "/out:decode$Run.dll" /incremental:no gate.obj paired.obj dispatch.obj "decode$Run.obj" @inputs
    if($LASTEXITCODE){throw 'Decoder link'}
}finally{Pop-Location}
