extern __declspec(thread) unsigned duoMode;
#ifdef WIDE_HYBRID
#include "wide-hybrid.h"
#endif
static inline unsigned duoIsPrivate(const void* src,size_t n){
#ifdef WIDE_HYBRID
    if(duoMode==4)return n>=3 && (MEM_readLE24(src)&WIDE_MARK)==WIDE_MARK;
#else
    (void)src;(void)n;
#endif
    return duoMode;
}
static __declspec(thread) BYTE duoMain[131072],duoSide[131072+8];
#ifdef WIDE_LEAN
extern BYTE* wideExpansion(void);
#else
static __declspec(thread) BYTE expanded[262144+64];
#endif
extern size_t duoExpand(BYTE*,const BYTE*,size_t,const BYTE*,size_t);
#ifdef DUO_WIDE
extern size_t wideRead(BYTE*,size_t*,const BYTE*,size_t);
#endif
#ifdef DUO_MERGE
extern unsigned duoReader(void);
extern size_t duoMerge(BYTE*,const BYTE*,size_t,size_t,const BYTE*,size_t);
extern size_t duoJoin(BYTE*,const BYTE*,size_t,const BYTE*,size_t);
#endif
static size_t duoRead(ZSTD_DCtx* dctx,const void* src,size_t n){
    size_t len,m,a,b,count;
#ifdef WIDE_LEAN
    BYTE* const expanded=wideExpansion();
#endif
#ifdef DUO_WIDE
#ifdef WIDE_LEAN
    {
#else
    if(duoMode==4){
#endif
        a=wideRead(expanded,&count,(const BYTE*)src,n);b=0;
        RETURN_ERROR_IF(a>n,corruption_detected,"wide");
        goto finish;
    }
#endif
#ifdef DUO_MERGE
    if(duoMode==3 && n>=6){
        size_t const raw=MEM_readLE24(src);
        size_t const bytes=MEM_readLE24((const BYTE*)src+3);
        if(raw>=12 && bytes>1 && bytes<raw){
            RETURN_ERROR_IF(raw>131072 || bytes>n-6,corruption_detected,"token bounds");
            a=6+bytes;
            b=borderOpen(duoSide,131072,(const BYTE*)src+a,n-a,&m);
            FORWARD_IF_ERROR(b,"escapes");
            ZSTD_memset(duoSide+m,0,8);
            if(duoReader()){
                count=duoMerge(expanded,(const BYTE*)src+6,bytes,raw,duoSide,m);
            }else{
                size_t const read=borderOpen(duoMain,131072,(const BYTE*)src,n,&len);
                FORWARD_IF_ERROR(read,"tokens");
                count=duoJoin(expanded,duoMain,len,duoSide,m);
            }
            goto finish;
        }
    }
#endif
    a=borderOpen(duoMain,131072,(const BYTE*)src,n,&len);
    FORWARD_IF_ERROR(a,"tokens");
    b=borderOpen(duoSide,131072,(const BYTE*)src+a,n-a,&m);
    FORWARD_IF_ERROR(b,"escapes");
    ZSTD_memset(duoSide+m,0,8);
    count=duoExpand(expanded,duoMain,len,duoSide,m);
#if defined(DUO_MERGE) || defined(DUO_WIDE)
finish:
#endif
    RETURN_ERROR_IF(count>131072,corruption_detected,"expanded literals");
    ZSTD_memset(expanded+count,0,64);
    dctx->litPtr=expanded;
    dctx->litSize=count;
    dctx->litBufferLocation=ZSTD_not_in_dst;
    return a+b;
}
