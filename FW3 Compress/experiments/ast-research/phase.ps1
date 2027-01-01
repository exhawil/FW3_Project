# Generate timer hooks only in the scratch tree. Fail closed on a source change.
param([string]$lib,[switch]$Codes)
$source=Get-Content -Raw -LiteralPath "$lib/compress/zstd_compress.c"
$lines=@(
    'const size_t bss = ZSTD_buildSeqStore(zc, src, srcSize);',
    'cSize = ZSTD_entropyCompressSeqStore(&zc->seqStore,',
    'size_t const cSize = ZSTD_compressLiterals(',
    'size_t const bitstreamSize = ZSTD_encodeSequences('
)
for($i=0;$i -lt $lines.Count;++$i){
    $s=$lines[$i]
    $lo=0
    $hi=$source.Length
    if($i -lt 2){
        $lo=$source.IndexOf('ZSTD_compressBlock_internal(ZSTD_CCtx* zc,')
        $hi=$source.IndexOf('static size_t ZSTD_compressBlock_targetCBlockSize_body')
    }
    $pos=$source.IndexOf($s,$lo,$hi-$lo)
    if($pos -lt 0 -or $pos -ne $source.LastIndexOf($s,$hi-1,$hi-$lo)){throw "Ambiguous hook $s"}
    $end=$source.IndexOf(';',$pos)+1
    if($end -le $pos){throw "Missing end of $s"}
    $source=$source.Insert($end," labSpan($i,stamp$i);").Insert($pos,"unsigned long long stamp$i=labClock(); ")
}
if($Codes){
    # Encode-only experiment. Slot 9 is otherwise used during inverse filtering.
    $code='stats.longOffsets = ZSTD_seqToCodes(seqStorePtr);'
    if($source.IndexOf($code) -lt 0 -or $source.IndexOf($code) -ne $source.LastIndexOf($code)){throw 'Ambiguous code hook'}
    $source=$source.Replace($code,"{ unsigned long long now=labClock(); $code labSpan(9,now); }")
}
$prefix='extern unsigned long long labClock(void); extern void labSpan(unsigned, unsigned long long);'
Set-Content -LiteralPath phase_compress.c -Encoding utf8 -Value ($prefix+"`n"+$source)
