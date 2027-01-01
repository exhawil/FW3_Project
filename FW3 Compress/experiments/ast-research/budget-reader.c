/* Private, trusted input. This reads the stock command stream without
   executing copies. A separate decoder verifies all original bytes. */
#include "decompress/zstd_decompress_block.c"
#include "budget.h"
#include "common/huf.h"
size_t budgetRaw(void* dst,size_t cap,const void* src,size_t n){
    return ZSTD_decompress(dst,cap,src,n);
}
size_t budgetCode(void* dst,size_t cap,const void* src,size_t n){
    U64 work[HUF_WORKSPACE_SIZE_U64];
    HUF_CREATE_STATIC_CTABLE(table,255);
    HUF_repeat repeat=HUF_repeat_none;
    size_t m;
    if(!n)return 0;
    if(cap<n)return (size_t)-1;
    m=HUF_compress4X_repeat(dst,cap,src,n,255,11,work,sizeof(work),table,&repeat,0);
    if(HUF_isError(m))return (size_t)-1;
    if(!m || m>=n){memcpy(dst,src,n);return n;}
    return m;
}
size_t budgetOpen(void* dst,size_t cap,const void* src,size_t n){
    U32 work[HUF_DECOMPRESS_WORKSPACE_SIZE_U32];
    HUF_CREATE_STATIC_DTABLEX2(table,HUF_TABLELOG_MAX);
    if(n==cap){if(n)memcpy(dst,src,n);return n;}
    if(n==1){memset(dst,*(const BYTE*)src,cap);return cap;}
    return HUF_decompress4X_hufOnly_wksp(table,dst,cap,src,n,work,sizeof(work),0);
}
__declspec(dllexport) void* beginBudget(const void* src,size_t n,size_t* h,size_t* checksum){
    ZSTD_frameHeader fh;
    ZSTD_DCtx* d;
    if(ZSTD_getFrameHeader(&fh,src,n)!=0 || fh.dictID)return NULL;
    *h=fh.headerSize;
    *checksum=4*fh.checksumFlag;
    d=ZSTD_createDCtx();
    if(!d)return NULL;
    if(ZSTD_isError(ZSTD_decompressBegin(d))){ZSTD_freeDCtx(d);return NULL;}
    return d;
}
__declspec(dllexport) void endBudget(void* state){ZSTD_freeDCtx((ZSTD_DCtx*)state);}
__declspec(dllexport) int readBudget(void* state,const void* src,size_t n,BudgetBlock* out,BudgetCommand* cmds,size_t cap){
    ZSTD_DCtx* d=(ZSTD_DCtx*)state;
    seqState_t s;
    int count=0,i;
    size_t head=ZSTD_decodeSeqHeaders(d,&count,src,n);
    if(head>n || (size_t)count>cap)return 1;
    out->count=(U32)count;
    out->header=(U32)head;
    if(!count)return head!=n;
    d->fseEntropy=1;
    for(i=0;i<3;++i)s.prevOffset[i]=d->entropy.rep[i];
    if(ZSTD_isError(BIT_initDStream(&s.DStream,(const BYTE*)src+head,n-head)))return 2;
    out->tail=8-ZSTD_highbit32(((const BYTE*)src)[n-1]);
    const ZSTD_seqSymbol* tables[]={d->LLTptr,d->OFTptr,d->MLTptr};
    ZSTD_fseState* states[]={&s.stateLL,&s.stateOffb,&s.stateML};
    for(i=0;i<3;++i){
        out->initial[i]=((const ZSTD_seqSymbol_header*)tables[i])->tableLog;
        ZSTD_initFseState(states[i],&s.DStream,tables[i]);
    }
    for(i=0;i<count;++i){
        int j;
        for(j=0;j<3;++j){
            ZSTD_seqSymbol const item=states[j]->table[states[j]->state];
            cmds[i].extra[j]=item.nbAdditionalBits;
            cmds[i].state[j]=i+1==count?0:item.nbBits;
        }
        seq_t seq=ZSTD_decodeSequence(&s,ZSTD_lo_isRegularOffset,i+1==count);
        cmds[i].literal=(U32)seq.litLength;
        cmds[i].match=(U32)seq.matchLength;
        cmds[i].distance=(U32)seq.offset;
    }
    if(!BIT_endOfDStream(&s.DStream))return 3;
    for(i=0;i<3;++i)d->entropy.rep[i]=(U32)s.prevOffset[i];
    return 0;
}
