# Private per-block hook. The external decoder owns 128 KiB + padding per thread.
param([string]$lib,[switch]$Direct)
$source=Get-Content -Raw -LiteralPath "$lib/decompress/zstd_decompress_block.c"
$prefix=@'
typedef BYTE* (*laneFn)(const BYTE*,size_t,const BYTE*,size_t);
static __declspec(thread) laneFn laneHook;
__declspec(dllexport) void setLaneHook(laneFn hook){laneHook=hook;}
'@
$hook=@'
    if (laneHook && dctx->litSize) {
        size_t const tail=dctx->litBufferLocation==ZSTD_split ? ZSTD_LITBUFFEREXTRASIZE : 0;
        BYTE* data;
        RETURN_ERROR_IF(dctx->litSize < tail, corruption_detected, "");
        data=laneHook(dctx->litPtr,dctx->litSize-tail,dctx->litExtraBuffer,tail);
        RETURN_ERROR_IF(data==NULL, corruption_detected, "");
        dctx->litPtr=data;
        dctx->litBufferEnd=data+dctx->litSize;
        dctx->litBufferLocation=ZSTD_not_in_dst;
    }
'@
if($Direct){
    $prefix+="`n"+@'
typedef void (*directFn)(BYTE*,size_t);
static __declspec(thread) directFn directHook;
__declspec(dllexport) void setDirectHook(directFn hook){directHook=hook;}
'@
    $fast=@'
    if (directHook && dctx->litSize && dctx->litBufferLocation!=ZSTD_split
        && (*(const BYTE*)src & 3) != set_basic && dctx->litPtr==dctx->litBuffer) {
        directHook(dctx->litBuffer,dctx->litSize);
    } else
'@
    $hook=$fast+"`n"+$hook
}
$marker="size_t`nZSTD_decompressBlock_internal(ZSTD_DCtx* dctx,"
$source=$source.Replace("`r`n","`n")
$at=$source.IndexOf($marker)
$key='    /* Build Decoding Tables */'
$pos=$source.IndexOf($key,$at)
if($at -lt 0 -or $pos -lt 0 -or $pos -ne $source.LastIndexOf($key)){throw 'Invalid decoder hook'}
$source=$source.Insert($pos,$hook+"`n").Insert($at,$prefix+"`n")
Set-Content -LiteralPath lane_decompress.c -Encoding utf8 -Value $source
