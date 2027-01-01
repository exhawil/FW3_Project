#ifndef HPRICE_FIXED
__declspec(thread) unsigned priceMode;
__declspec(dllexport) void setPrice(unsigned id){priceMode=id;}
#endif
#ifdef HPRICE_TRACE
__declspec(thread) Price currentPrice;
static __declspec(thread) Price* trace;
static __declspec(thread) unsigned used,capacity;
__declspec(dllexport) unsigned tracePrice(Price* output,unsigned slots){
    unsigned count=used;
    trace=output;capacity=slots;used=0;return count;
}
#endif
size_t ZSTD_compressLiterals(void* dst,size_t cap,const void* src,size_t n,
    void* space,size_t spaceSize,const ZSTD_hufCTables_t* prev,ZSTD_hufCTables_t* next,
    ZSTD_strategy strategy,int disabled,int suspect,int bmi2){
    size_t answer;
    HP(currentPrice=(Price){0};currentPrice.raw=(U32)n;currentPrice.prev=prev->repeatMode;
       currentPrice.suspect=suspect;currentPrice.start=__rdtsc());
    answer=priceLiterals(dst,cap,src,n,space,spaceSize,prev,next,strategy,disabled,suspect,bmi2);
    HP(currentPrice.stop=__rdtsc();
       currentPrice.packed=ZSTD_isError(answer)?0:(U32)answer;
       currentPrice.kind=currentPrice.packed?(*(const BYTE*)dst&3):4;
       if(trace){if(used<capacity)trace[used]=currentPrice;++used;});
    return answer;
}
