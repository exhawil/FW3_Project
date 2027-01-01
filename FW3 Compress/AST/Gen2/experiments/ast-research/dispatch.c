/* Isolate the lab parser without changing any vendor source. */
#define ZSTD_compressBlock_fast researchStock
#include "compress/zstd_fast.c"
#undef ZSTD_compressBlock_fast
extern size_t researchPair(ZSTD_MatchState_t*,SeqStore_t*,U32*,const void*,size_t);
extern int researchFlat(const void*,size_t);
extern size_t researchWeave(ZSTD_MatchState_t*,SeqStore_t*,U32*,const void*,size_t);
extern size_t researchAhead(ZSTD_MatchState_t*,SeqStore_t*,U32*,const void*,size_t);
extern size_t researchSlot(ZSTD_MatchState_t*,SeqStore_t*,U32*,const void*,size_t);
size_t ZSTD_compressBlock_fast(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32 rep[ZSTD_REP_NUM],
                               const void* src,size_t len){
    if(ms->cParams.windowLog==22 && ms->cParams.targetLength>=41 &&
       ms->cParams.targetLength<=46)
        return researchPair(ms,seq,rep,src,len);
    if(ms->cParams.windowLog==22 && ms->cParams.targetLength>=47 &&
       ms->cParams.targetLength<=49){
        unsigned const profile=ms->cParams.targetLength;
        int const flat=researchFlat(src,len);
        size_t tail;
        ms->cParams.targetLength=flat ? (profile==47 ? 7 : profile==48 ? 19 : 44) : 0;
        tail=flat && profile==49 ? researchPair(ms,seq,rep,src,len)
                                 : researchStock(ms,seq,rep,src,len);
        ms->cParams.targetLength=profile;
        return tail;
    }
    if(ms->cParams.targetLength>=51 &&
       ms->cParams.targetLength<=91)
        return researchWeave(ms,seq,rep,src,len);
    if(ms->cParams.targetLength>=92 && ms->cParams.targetLength<=99)
        return researchAhead(ms,seq,rep,src,len);
    if((ms->cParams.targetLength>=100 && ms->cParams.targetLength<=115) || ms->cParams.targetLength==117 ||
       (ms->cParams.targetLength>=127 && ms->cParams.targetLength<=142) ||
       (ms->cParams.targetLength>=147 && ms->cParams.targetLength<=224) ||
        ms->cParams.targetLength==226)
        return researchSlot(ms,seq,rep,src,len);
    return researchStock(ms,seq,rep,src,len);
}
#ifdef LAB_SEGMENTS
#define ZSTD_splitBlock researchStockSplit
#include "compress/zstd_preSplit.c"
#undef ZSTD_splitBlock
#endif
