/* No borrowed input or output space, including the final short block. */
extern __declspec(thread) unsigned borderMode;
static __declspec(thread) BYTE borderMain[131072+64];
extern __declspec(thread) BYTE borderSide[43696];
extern __declspec(thread) size_t borderCount;
static size_t borderOpen(BYTE* dst,size_t capacity,const BYTE* src,size_t n,size_t* raw){
    U32 work[HUF_DECOMPRESS_WORKSPACE_SIZE_U32];
    HUF_CREATE_STATIC_DTABLEX2(table,HUF_TABLELOG_MAX);
    size_t size,bytes;
    RETURN_ERROR_IF(n<6,corruption_detected,"border header");
    size=MEM_readLE24(src);bytes=MEM_readLE24(src+3);
    RETURN_ERROR_IF(size>capacity || bytes>size || bytes>n-6,corruption_detected,"border lengths");
    if(size==bytes){if(size)ZSTD_memcpy(dst,src+6,size);}
    else if(bytes==1)ZSTD_memset(dst,src[6],size);
    else{
        RETURN_ERROR_IF(!bytes,corruption_detected,"empty code");
        RETURN_ERROR_IF(HUF_decompress4X_hufOnly_wksp(table,dst,size,src+6,bytes,work,sizeof(work),0)!=size,
                        corruption_detected,"border huf");
    }
    *raw=size;
    return bytes+6;
}
static size_t borderBlock(ZSTD_DCtx* dctx,const void* src,size_t n){
    size_t one,two,mainSize;
    one=borderOpen(borderMain,131072,(const BYTE*)src,n,&mainSize);
    FORWARD_IF_ERROR(one,"main");
    two=borderOpen(borderSide,43690,(const BYTE*)src+one,n-one,&borderCount);
    FORWARD_IF_ERROR(two,"side");
    RETURN_ERROR_IF(mainSize+borderCount>131072 || (borderMode==1 && borderCount),corruption_detected,"side count");
    dctx->litPtr=borderMain;
    borderSide[borderCount]=0; /* one safe lookahead at the exhausted cursor */
    dctx->litSize=mainSize;
    dctx->litBufferLocation=ZSTD_not_in_dst;
    return one+two;
}
