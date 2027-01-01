extern __declspec(thread) unsigned duoMode;
#ifdef WIDE_HYBRID
#include "wide-hybrid.h"
#endif
static __declspec(thread) BYTE mainTokens[131072],escapedTokens[131072];
extern size_t duoPack(const BYTE*,size_t,BYTE*,BYTE*,size_t*);
#ifdef DUO_WIDE
extern size_t wideWrite(BYTE*,size_t,const BYTE*,size_t);
#endif
#ifdef DUO_MERGE
static __declspec(thread) BYTE transposed[131072];
extern void duoSplit(const BYTE*,size_t,BYTE*);
#endif
static size_t duoWrite(BYTE* dst,size_t cap,const BYTE* src,size_t len,void* ws,size_t size){
    size_t side,bytes,a,b;
    RETURN_ERROR_IF(len>131072,srcSize_wrong,"duo");
#ifdef DUO_WIDE
#ifdef WIDE_LEAN
    {
#else
    if(duoMode==4){
#endif
        size_t const total=wideWrite(dst,cap,src,len);
        RETURN_ERROR_IF(total>cap,dstSize_tooSmall,"wide");
        return total;
    }
#endif
    bytes=duoPack(src,len,mainTokens,escapedTokens,&side);
#ifdef DUO_MERGE
    if(duoMode==3 && bytes>=12){
        duoSplit(mainTokens,bytes,transposed);
        a=borderCode(dst,cap,transposed,bytes,ws,size);
        /* A raw block has no Huffman lanes and keeps original order. */
        if(a==bytes+6)ZSTD_memcpy(dst+6,mainTokens,bytes);
    }else
#endif
    a=borderCode(dst,cap,mainTokens,bytes,ws,size);
    FORWARD_IF_ERROR(a,"tokens");
    b=borderCode(dst+a,cap-a,escapedTokens,side,ws,size);
    FORWARD_IF_ERROR(b,"escapes");
    return a+b;
}
