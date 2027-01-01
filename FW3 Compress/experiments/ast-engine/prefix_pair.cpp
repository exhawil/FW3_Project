// Independent paired lookup for AST's six-byte keys. Preserve the pinned
// Zstd fast prefix search order, including collisions and repcode history.
extern "C" {
#include "compress/zstd_fast.h"
}
#include "compact_count.hpp"
#include "prefix_profile.hpp"
#include <utility>
#include <algorithm>

namespace {
// Keep the two active distances local across table updates. A sampled
// scan passes them on to the selected loop at a sequence boundary.
struct ScanResult {
    size_t tail;
    U32 recent,previous;
};
template<bool sample,bool eager,unsigned bits=15>
ScanResult scan(const BYTE* __restrict base,U32 low,U32* __restrict table,
                SeqStore_t* __restrict seq,const BYTE* start,
                const BYTE* p,const BYTE* end,U32 recent,U32 previous) {
    const auto firstLit=seq->lit;
    const auto firstSeq=seq->sequences;
    const auto floor=base+low;
    auto anchor=start;
    const auto insert=[&](const BYTE* q) { table[ZSTD_hash6Ptr(q,bits)]=U32(q-base); };
    while(end-p>=12) {
        constexpr size_t interval=1u<<(kSearchStrength-1);
        static_assert(interval>=4 && interval%2==0);
        unsigned step=3,ahead=2;
        size_t threshold=2*interval;
        const BYTE* origin=p;
        const BYTE* hit;
        const BYTE* from;
        U32 code;
        size_t insertKey;
        const BYTE* matchEnd;
        U64 key=MEM_readLE64(p);
        auto a=ZSTD_hash6(key,bits,0),b=ZSTD_hash6(key>>8,bits,0);
        // The first 63 misses advance by two bytes. Stop at the first
        // variable-step probe or the first position with <12 bytes left.
        const BYTE* const stop=p+std::min(size_t(end-p)-11,interval-2);
        enum class Probe {miss,rep,match};
        auto probe=[&]<bool fixed>() {
            const U32 cur=U32(p-base);
            const U32 oldA=table[a];
            // The second probe observes the first insertion on a collision.
            table[a]=cur;
            const U32 second=table[b];
            bool firstMatch=false,secondMatch=false;
            if constexpr(eager) {
                // Stale entries read the prefix start but cannot match.
                const auto wordA=MEM_readLE32(base+(oldA>=low?oldA:low));
                const auto wordB=MEM_readLE32(base+(second>=low?second:low));
                firstMatch=(oldA>=low) & (wordA==U32(key));
                secondMatch=(second>=low) & (wordB==U32(key>>8));
            }
            table[b]=cur+1;
            const auto q=p+(fixed?2:ahead);
            // q always has at least ten bytes left. Carry keys only on
            // a miss, never table values that an insertion could invalidate.
            const U64 next=MEM_readLE64(q);
            const auto nextA=ZSTD_hash6(next,bits,0),nextB=ZSTD_hash6(next>>8,bits,0);
            // Zero points at q itself, a readable but ineligible match.
            if(U32(next)==MEM_readLE32(q-recent) && recent) {
                insertKey=(fixed || ahead==2)?nextA:ZSTD_hash6Ptr(p+2,bits);
                hit=q;from=q-recent;
                // The four known bytes fix the forward comparison point.
                // Extending left changes only the start of this sequence.
                matchEnd=hit+4;
                matchEnd+=fw3::ast::engine::detail::prefixLength(matchEnd,from+4,end);
                const unsigned back=hit[-1]==from[-1];
                hit-=back;
                code=REPCODE1_TO_OFFBASE;
                return Probe::rep;
            }
            // Compare a readable word first. Stale slots point at the floor
            // for the load only, even if its bytes happen to match the key.
            if(eager ? firstMatch : ((MEM_readLE32(base+std::max(oldA,low))==U32(key)) && (oldA>=low))) {
                insertKey=(fixed || ahead==2)?nextA:ZSTD_hash6Ptr(p+2,bits);
                hit=p;from=base+oldA;
                return Probe::match;
            }
            if(eager ? secondMatch : ((MEM_readLE32(base+std::max(second,low))==U32(key>>8)) && (second>=low))) {
                if(fixed || step<=4)table[nextA]=U32(q-base);
                ++p;
                // After advancing p the second lookahead key names p+2.
                insertKey=(fixed || ahead==2)?nextB:ZSTD_hash6Ptr(p+2,bits);
                hit=p;from=base+second;
                return Probe::match;
            }
            p=q;
            key=next;a=nextA;b=nextB;
            return Probe::miss;
        };
        do {
            const auto found=probe.template operator()<true>();
            if(found==Probe::rep)goto emit;
            if(found==Probe::match)goto extend;
        }while(p<stop);
        if(end-p<12)goto finish;
        // At offset 126 the next key is still two bytes ahead. The
        // following miss adopts step 3, preserving the original key order.
        for(;;) {
            const auto found=probe.template operator()<false>();
            if(found==Probe::rep)goto emit;
            if(found==Probe::match)goto extend;
            ahead=step;
            if(size_t(p-origin)+ahead>=threshold) {
                ++step;
                threshold+=interval;
            }
            if(size_t(end-p)<ahead+10)goto finish;
        }
extend:
        previous=recent;
        recent=U32(hit-from);
        code=OFFSET_TO_OFFBASE(recent);
        matchEnd=hit+4;
        matchEnd+=fw3::ast::engine::detail::prefixLength(matchEnd,from+4,end);
        while(hit>anchor && from>floor && hit[-1]==from[-1]){--hit;--from;}
emit:
        const auto length=unsigned(matchEnd-hit);
        ZSTD_storeSeq(seq,size_t(hit-anchor),anchor,end,code,length);
        anchor=matchEnd;
        if(end-anchor>=8) {
            // The common two-byte step already hashed this position.
            // Backward extension moves hit and from but leaves p intact.
            table[insertKey]=U32(p+2-base);
            insert(anchor-2);
            while(end-anchor>=8 && previous && MEM_read32(anchor)==MEM_read32(anchor-previous)) {
                const auto run=4+fw3::ast::engine::detail::prefixLength(anchor+4,anchor+4-previous,end);
                insert(anchor);
                ZSTD_storeSeqOnly(seq,0,REPCODE1_TO_OFFBASE,run);
                std::swap(recent,previous);
                anchor+=run;
            }
        }
        p=anchor;
        // Switch at most once, at a completed sequence boundary. Keep
        // live offsets and indices, including invalidated repcodes, intact.
        if constexpr(sample) {
            if(anchor-start>=4096 && end-anchor>=4096) {
                const auto bytes=anchor-start;
                const auto matched=bytes-(seq->lit-firstLit);
                const auto count=seq->sequences-firstSeq;
                if(matched*4>=bytes*3 && matched>=24*count)
                    return scan<false,true,bits>(base,low,table,seq,anchor,anchor,end,recent,previous);
                return scan<false,false,bits>(base,low,table,seq,anchor,anchor,end,recent,previous);
            }
        }
    }
finish:
    return {size_t(end-anchor),recent,previous};
}
}

extern "C" size_t ast_prefix_pair(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,
                                  const void* src,size_t n) {
    const auto bits=ms->cParams.hashLog;
    if(!fw3::ast::engine::detail::pairedProfile(ms->cParams,n))
        return ZSTD_compressBlock_fast(ms,seq,rep,src,n);

    const auto start=static_cast<const BYTE*>(src);
    const auto end=start+n;
    const auto base=ms->window.base;
    const U32 low=ZSTD_getLowestPrefixIndex(ms,U32(end-base),ms->cParams.windowLog);
    if(low>U32(start-base))return ZSTD_compressBlock_fast(ms,seq,rep,src,n);
    const auto floor=base+low;
    auto table=ms->hashTable;
    auto p=start+(start==floor);
    const auto history=U32(p-base)-ZSTD_getLowestPrefixIndex(ms,U32(p-base),ms->cParams.windowLog);
    const U32 recent=rep[0]<=history?rep[0]:0,previous=rep[1]<=history?rep[1]:0;
    const U32 saved=recent?0:rep[0];
    // Small frames can have a reduced hash table. Use its actual width
    // and skip the 4 KiB sampling decision for these short searches.
    const auto result=bits==13 ? scan<false,false,13>(base,low,table,seq,start,p,end,recent,previous) :
                    bits==14 ? scan<false,false,14>(base,low,table,seq,start,p,end,recent,previous) :
                               scan<true,false,15>(base,low,table,seq,start,p,end,recent,previous);
    if(result.previous)rep[1]=result.previous;
    else if(saved && result.recent)rep[1]=saved;
    if(result.recent)rep[0]=result.recent;
    return result.tail;
}
