// Experimental no-dictionary fast parser, pinned to the lzbench Zstd ABI.
// Only used for one-shot frames of at most 4 MiB. Stock Zstd decodes the result.
extern "C" {
#include "compress/zstd_compress_internal.h"
}

#include "weave.hpp"
#include "lookahead.hpp"
#ifdef LAB_ABLATE
#include <cstdlib>
#include <cstdio>
#include "ablate.hpp"
#endif
#ifdef LAB_SEGMENTS
#include "segment.hpp"
#include "write-audit.hpp"
#endif
#include "slot.hpp"
// Check four separated windows in a source block. A uniform high nibble
// alone is not evidence that we can discard matches, so keep probing.
extern "C" int researchFlat(const void* src,size_t len){
    if(len<1024)return 0;
    const auto* p=static_cast<const BYTE*>(src);
    unsigned counts[16]={};
    for(unsigned j=0;j<4;++j){
        auto start=(len-128)*j/3;
        for(unsigned i=0;i<128;++i)++counts[p[start+i]>>4];
    }
    unsigned spread=0;
    for(auto n:counts){
        int delta=int(n)-32;
        spread+=unsigned(delta*delta);
    }
    return spread<1536;
}

namespace {
template<int policy>
inline unsigned choose(const BYTE* p){
    if constexpr(policy==0)return 0;
    if constexpr(policy==1)return p[0]<p[1];
    // Order by a content-derived rank independent of the hash table bucket.
    U64 x=MEM_readLE64(p);
    U32 a=U32(x)*0x9e3779b1u,b=U32(x>>8)*0x9e3779b1u;
    return a<b;
}
template<int policy, unsigned key>
size_t parse(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t len){
    const BYTE* base=ms->window.base;
    const BYTE* anchor=static_cast<const BYTE*>(src);
    const BYTE* end=anchor+len;
    const U32 low=ZSTD_getLowestPrefixIndex(ms,U32(end-base),ms->cParams.windowLog);
    U32* table=ms->hashTable;
    const unsigned log=ms->cParams.hashLog;
    auto slot=[&](const BYTE* p)->U32&{return table[ZSTD_hashPtr(p,log,key)];};
    auto r0=rep[0],r1=rep[1],r2=rep[2];
    const BYTE* p=anchor;
    while(end-p>=12){
        // Probe one representative of each adjacent pair. An unaligned copy
        // can select the same representative even when the pair phase changes.
        const BYTE* q=p+choose<policy>(p);
        auto& cell=slot(q);
        const U32 previous=cell;
        const U32 pos=U32(q-base);
        cell=pos;
        const BYTE* start;
        U32 off;
        U32 distance;
        if(r0<=U32(p+2-base)-low && MEM_read32(p+2)==MEM_read32(p+2-r0)){
            distance=r0;
            off=REPCODE1_TO_OFFBASE;
            start=p+2;
            // Rep 1 requires a nonempty literal run.
            if(U32(start-base)>low+distance && start[-1]==(start-distance)[-1])--start;
        }else if(previous>=low && previous<pos && MEM_read32(q)==MEM_read32(base+previous)){
            start=q;
            distance=pos-previous;
            off=OFFSET_TO_OFFBASE(distance);
            while(start>anchor && U32(start-base)>low+distance &&
                  start[-1]==(start-distance)[-1])--start;
            r2=r1;r1=r0;r0=distance;
        }else{
            auto skip=2+size_t(p-anchor)/256;
            if(skip>size_t(end-p))break;
            p+=skip;
            continue;
        }
        const auto n=4+ZSTD_count(start+4,start+4-distance,end);
        ZSTD_storeSeq(seq,size_t(start-anchor),anchor,end,off,n);
        anchor=p=start+n;
        if(end-p<8)break;
        slot(p-2)=U32(p-2-base);
        while(end-p>=8 && r1<=U32(p-base)-low && MEM_read32(p)==MEM_read32(p-r1)){
            const auto run=4+ZSTD_count(p+4,p+4-r1,end);
            ZSTD_storeSeq(seq,0,p,end,REPCODE1_TO_OFFBASE,run);
            auto temp=r1;r1=r0;r0=temp;
            anchor=p=p+run;
        }
    }
    rep[0]=r0;rep[1]=r1;rep[2]=r2;
    return size_t(end-anchor);
}
}
extern "C" size_t researchPair(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,
                               const void* src,size_t len){
    switch(ms->cParams.targetLength){
        case 41:return parse<0,7>(ms,seq,rep,src,len);
        case 42:return parse<1,7>(ms,seq,rep,src,len);
        case 43:return parse<2,7>(ms,seq,rep,src,len);
        case 44:return parse<0,6>(ms,seq,rep,src,len);
        case 45:return parse<1,6>(ms,seq,rep,src,len);
        default:return parse<2,6>(ms,seq,rep,src,len);
    }
}
