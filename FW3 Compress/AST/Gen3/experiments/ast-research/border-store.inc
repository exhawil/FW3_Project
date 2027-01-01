/* Included by both parser translation units, after the stock store. */
#ifdef __cplusplus
extern "C" {
#endif
extern __declspec(thread) unsigned borderMode;
extern __declspec(thread) BYTE borderSide[43696];
extern __declspec(thread) size_t borderCount;
#ifdef __cplusplus
}
#endif
FORCE_INLINE_TEMPLATE void borderStore(SeqStore_t* seq,size_t ll,const BYTE* src,
                                      const BYTE* limit,U32 code,size_t match){
    /* Keep original length and repcode semantics in the sequence. Retract
       only the literal cursor. The regular store already has tail padding. */
#if defined(BORDER_DIRECT)
    const size_t has=ll!=0;
    /* At least the match byte is readable on a zero-literal command.
       The next nonempty command replaces the speculative side store. */
    borderSide[borderCount]=src[ll-has];
    borderCount+=has;
    ZSTD_storeSeq(seq,ll,src,limit,code,match);
    seq->lit-=has;
#else
    ZSTD_storeSeq(seq,ll,src,limit,code,match);
    if(borderMode>=2 && ll){
        borderSide[borderCount++]=src[ll-1];
        --seq->lit;
    }
#endif
}
#define ZSTD_storeSeq borderStore
