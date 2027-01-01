# Relink two isolated translation units against the original 659 lab objects.
param([string]$Llvm,[string]$Lzbench,[string]$Objects,[int]$Run,[int]$Fixed=-1,[switch]$Trace,[switch]$Capture,
      [int]$Hist=0,[int]$Write=0)
$ErrorActionPreference='Stop'
$lib="$Lzbench/lz+entropy/zstd/lib"
$huf="$lib/compress/huf_compress.c"
$lit="$lib/compress/zstd_compress_literals.c"
if((Get-FileHash $huf).Hash -ne 'EF6F50AF115F85BE81921A83C27694F572CFCF2DB83DC0AC4C698990F02A67B9' -or
   (Get-FileHash $lit).Hash -ne 'A8F25F1BD4C0D2D9DDA3355D2103C9DFBD0B7056BFD373E29E923662BFEA5596'){throw 'review codec version'}
function Edit-PriceSection([string]$key,[string]$body){
    if(!$script:s.Contains($key) -or $script:s.IndexOf($key) -ne $script:s.LastIndexOf($key)){throw "ambiguous $key"}
    $script:s=$script:s.Replace($key,$body)
}
function Add-PriceHook([string]$key,[string]$body){Edit-PriceSection $key ($body+[Environment]::NewLine+$key)}
$s=Get-Content $huf -Raw
Add-PriceHook '    /* Heuristic : If old table is valid, use it for small inputs */' @'
    if(setting & 1)flags &= ~HUF_flags_suspectUncompressible;
    if(setting & 8)flags |= HUF_flags_optimalDepth;
    if(setting & 16)flags &= ~HUF_flags_preferRepeat;
    if((setting & 32) && srcSize<=4096)flags |= HUF_flags_preferRepeat;
    if(setting & 64)flags |= HUF_flags_preferRepeat;
    if(setting & 128)huffLog=HUF_TABLELOG_MAX;
'@
Add-PriceHook 'if (largestTotal <= ((2 * SUSPECT_INCOMPRESSIBLE_SAMPLE_SIZE)' 'HP(currentPrice.sample=(U32)largestTotal);'
Add-PriceHook 'if (largest == srcSize) { *ostart' 'HP(currentPrice.hist=__rdtsc();currentPrice.peak=(U32)largest;currentPrice.maxsym=maxSymbolValue);'
Edit-PriceSection 'if (largest <= (srcSize >> 7)+4)' 'if (!(setting&2) && largest <= (srcSize >> 7)+4)'
Add-PriceHook '    /* Heuristic : use existing table for small inputs */' 'HP(currentPrice.valid=(repeat && *repeat!=HUF_repeat_none));'
Add-PriceHook '    /* Build Huffman Tree */' 'HP(currentPrice.build=__rdtsc());'
Add-PriceHook '        /* Check if using previous huffman table is beneficial */' 'HP(currentPrice.tree=(U32)hSize);'
Add-PriceHook 'if (oldSize <= hSize + newSize' 'HP(currentPrice.oldest=(U32)oldSize;currentPrice.newest=(U32)newSize);'
Add-PriceHook '    size_t const cSize = (nbStreams==HUF_singleStream)' '    HP(currentPrice.emit=__rdtsc());'
if($Capture){
    Add-PriceHook 'static size_t HUF_compressCTable_internal(' @'
typedef void (*priceCapture)(unsigned,const void*,size_t,const void*,int);
static __declspec(thread) priceCapture observer;
__declspec(dllexport) void setObserver(priceCapture hook){observer=hook;}
__declspec(dllexport) size_t standardCount(unsigned* counts,unsigned* high,const void* input,size_t n,void* scratch,size_t bytes){
    return HIST_count_wksp(counts,high,input,n,scratch,bytes);
}
__declspec(dllexport) size_t standardWrite(void* dst,size_t cap,const void* input,size_t n,const void* ct,int flags){
    return HUF_compress4X_usingCTable_internal(dst,cap,input,n,(const HUF_CElt*)ct,flags);
}
'@
    Add-PriceHook '    {   CHECK_V_F(largest, HIST_count_wksp (table->count' '    if(observer)observer(0,src,srcSize,NULL,flags);'
    Add-PriceHook '    size_t const cSize = (nbStreams==HUF_singleStream)' '    if(observer && nbStreams!=HUF_singleStream)observer(1,src,srcSize,CTable,flags);'
}
if($Hist -or $Write){
    $bridge=@'
extern size_t priceCount(unsigned,unsigned*,unsigned*,const void*,size_t);
extern size_t priceWrite(unsigned,void*,size_t,const void*,size_t,const HUF_CElt*,int);
static size_t priceFour(void* dst,size_t cap,const void* src,size_t n,const HUF_CElt* table,int flags){
    size_t const room=(n*HUF_readCTableHeader(table).tableLog+7)/8+18;
    if(HP_WRITE && n>=1024 && n<=131072 && cap>=room)
        return priceWrite(HP_WRITE,dst,cap,src,n,table,flags);
    return HUF_compress4X_usingCTable_internal(dst,cap,src,n,table,flags);
}
static size_t priceFreq(unsigned* dst,unsigned* high,const void* src,size_t n,void* work,size_t cap){
    if(HP_HIST && n && n<=131072 && *high==255)
        return priceCount(HP_HIST,dst,high,src,n);
    return HIST_count_wksp(dst,high,src,n,work,cap);
}
'@
    Add-PriceHook 'static size_t HUF_compressCTable_internal(' $bridge
    Edit-PriceSection 'HUF_compress4X_usingCTable_internal(op, (size_t)(oend - op), src, srcSize, CTable, flags);' 'priceFour(op, (size_t)(oend - op), src, srcSize, CTable, flags);'
    Edit-PriceSection 'HIST_count_wksp (table->count' 'priceFreq (table->count'
}
Set-Content hp-huf.c -Encoding ascii -Value ('#include "hprice.h"'+[Environment]::NewLine+$s)
$s=Get-Content $lit -Raw
Edit-PriceSection 'size_t ZSTD_compressLiterals (' 'static size_t priceLiterals ('
Add-PriceHook '    {   size_t const minGain = ZSTD_minGain(srcSize, strategy);' 'HP(currentPrice.encoded=HUF_isError(cLitSize)?0:(U32)cLitSize);'
Edit-PriceSection 'size_t const minGain = ZSTD_minGain(srcSize, strategy);' 'size_t const minGain = (setting&4)?3:ZSTD_minGain(srcSize, strategy);'
Set-Content hp-lit.c -Encoding ascii -Value ('#include "hprice.h"'+[Environment]::NewLine+$s+[Environment]::NewLine+'#include "hprice-wrap.inc"')
$opts=@('/nologo','/MD','/DNDEBUG','/O2','/clang:-O3','/clang:-march=alderlake','/clang:-flto=full','/Gy','/Gw',"/I$PSScriptRoot","/I$lib","/I$lib/compress")
if($Trace){$opts+='/DHPRICE_TRACE'}
if($Fixed -ge 0){$opts+="/DHPRICE_FIXED=$Fixed"}
$custom=@()
if($Hist -or $Write){
    $opts+=@("/DHP_HIST=$Hist","/DHP_WRITE=$Write")
    & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc @opts /std:c++20 /EHsc /DNOMINMAX /c "$PSScriptRoot/hprice-kernels.cpp" "$PSScriptRoot/../ast-engine/literal_bits.cpp"
    if($LASTEXITCODE){throw 'custom kernels'}
    $custom=@('hprice-kernels.obj','literal_bits.obj')
}
foreach($f in 'hp-huf','hp-lit'){
    & "$Llvm/clang-cl.exe" --target=x86_64-pc-windows-msvc @opts /c "$f.c"
    if($LASTEXITCODE){throw "compile $f"}
}
$inputs=Get-ChildItem -LiteralPath $Objects -Filter *.obj |Where-Object Name -NotIn @('lzbench.obj','rivals.obj','threadpool.obj','zstd_fast.obj','zstd_preSplit.obj','zstd_decompress_block.obj','huf_compress.obj','zstd_compress_literals.obj')|ForEach-Object FullName
if($inputs.Count -ne 23){throw 'stock objects'}
& "$Llvm/ld.lld.exe" -flavor link /nologo '/opt:ref,icf,lldlto=3' /dll "/out:price$Run.dll" /incremental:no gate.obj paired.obj dispatch.obj decode15.obj hp-huf.obj hp-lit.obj @custom @inputs
if($LASTEXITCODE){throw 'link'}
