# Private instrumentation in the scratch source only.
param([string]$lib)
$source=Get-Content -Raw -LiteralPath "$lib/compress/zstd_compress.c"
$start=$source.IndexOf('ZSTD_compressBlock_internal(ZSTD_CCtx* zc,')
$stop=$source.IndexOf('static size_t ZSTD_compressBlock_targetCBlockSize_body',$start)
$key='/* encode sequences and literals */'
$pos=$source.IndexOf($key,$start,$stop-$start)
if($pos -lt 0 -or $pos -ne $source.LastIndexOf($key,$stop-1,$stop-$start)){throw 'Missing or ambiguous entropy hook'}
$prefix=@'
typedef void (*sequenceHook)(void*, const unsigned*, const unsigned*, const void*, size_t);
static __declspec(thread) sequenceHook labHook;
__declspec(dllexport) void setSequenceHook(sequenceHook hook){ labHook=hook; }
'@
$hook=@'
    if (labHook) labHook(&zc->seqStore, zc->blockState.prevCBlock->rep,
                         zc->blockState.nextCBlock->rep, src, srcSize);

'@
$source=$source.Insert($pos,$hook)
$pos=$source.IndexOf('ZSTD_compressBlock_internal(ZSTD_CCtx* zc,')
$pos=$source.LastIndexOf('static size_t',$pos)
if($pos -lt 0){throw 'Cannot insert setter'}
Set-Content -LiteralPath sequence_compress.c -Encoding utf8 -Value ($source.Insert($pos,$prefix+"`n"))
