// The single-table compressor refreshes recent history before searching
// each literal gap. Use the pinned insertion order, including collisions.
extern "C" {
#include "compress/zstd_fast.h"
}

extern "C" void ast_fill_gap_index(ZSTD_MatchState_t* ms,const void* end,
                                   ZSTD_dictTableLoadMethod_e mode,ZSTD_tableFillPurpose_e purpose) {
    if(ms->cParams.minMatch!=6 || mode!=ZSTD_dtlm_fast || purpose!=ZSTD_tfp_forCCtx) {
        ZSTD_fillHashTable(ms,end,mode,purpose);
        return;
    }
    const auto base=ms->window.base;
    auto pos=ms->nextToUpdate;
    const auto stop=static_cast<const BYTE*>(end)-base;
    // Upstream inserts while pos+3 < stop-8+2, i.e. stop-pos >= 10.
    if(stop<10 || pos>stop-10)return;
    const U32 last=U32(stop-10);
    const auto bits=ms->cParams.hashLog;
    auto table=ms->hashTable;
    // Adjacent six-byte keys span nine bytes. Use independent loads
    // and preserve store order on collisions. The last load has >=10 bytes.
    while(last-pos>=9) {
        const auto h0=ZSTD_hash6Ptr(base+pos,bits);
        const auto h1=ZSTD_hash6Ptr(base+pos+3,bits);
        const auto h2=ZSTD_hash6Ptr(base+pos+6,bits);
        const auto h3=ZSTD_hash6Ptr(base+pos+9,bits);
        table[h0]=pos;
        table[h1]=pos+3;
        table[h2]=pos+6;
        table[h3]=pos+9;
        pos+=12;
        if(pos>last)return;
    }
    for(;pos<=last;pos+=3)table[ZSTD_hash6Ptr(base+pos,bits)]=pos;
}
