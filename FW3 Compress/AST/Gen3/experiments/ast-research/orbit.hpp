#pragma once
// Experimental dictionary-free AST search. The two tables are owned by
// the pinned encoder. This implementation publishes only backward references.
#include <algorithm>
#include <utility>
#include <bit>
#include <cstring>
#include "../ast-engine/compact_count.hpp"
#include "orbit-dense.hpp"
#include "orbit-front.hpp"
#include "short-search.hpp"
extern unsigned orbitMode;
namespace orbit {
inline bool eligible(const ZSTD_MatchState_t* ms,const void* src,size_t n){
    if(!orbitMode || n<16)return false;
    const auto& p=ms->cParams;
#if defined(GAP_FINAL)
    if((orbitMode&128) && p.hashLog!=17)return false;
#endif
    if((orbitMode&256) && p.hashLog!=17)return false;
    if(p.chainLog!=13 || !((p.hashLog==15 && p.minMatch==6) ||
       (p.hashLog==17 && p.minMatch==5 && (orbitMode&32))))return false;
    const U32 start=U32(static_cast<const BYTE*>(src)-ms->window.base);
    return ZSTD_getLowestPrefixIndex(ms,U32(start+n),p.windowLog)<=start;
}
template<unsigned bits,unsigned policy>
size_t find(ZSTD_MatchState_t* ms,SeqStore_t* seq,U32* rep,const void* src,size_t n){
    const auto base=ms->window.base;
    const auto start=static_cast<const BYTE*>(src),end=start+n;
    const auto floor=ZSTD_getLowestPrefixIndex(ms,U32(end-base),ms->cParams.windowLog);
    const auto lower=base+floor;
    auto wide=ms->hashTable,narrow=ms->chainTable;
    auto anchor=start;
    U32 last=rep[0],older=rep[1];
    const auto small=[](U64 w){return bits==15?ZSTD_hash6(w,13,0):ZSTD_hash5(w,13,0);};
    const auto big=[](U64 w){return ZSTD_hash8(w,bits,0);};
    const auto index=[&](const BYTE* p){
        auto w=MEM_readLE64(p);
        wide[big(w)]=narrow[small(w)]=U32(p-base);
    };
    auto p=start+(start==lower);
    while(end-p>=9){
        const U32 at=U32(p-base);
        const auto word=MEM_readLE64(p);
        auto slot=big(word);
        auto candidate=wide[slot];
        wide[slot]=at;
        const auto valid=[&](U32 f){return f>floor && f<at;};
        const auto hit=[&](U32 f){return valid(f) && MEM_readLE64(base+f)==word;};
        auto left=p;
        const BYTE* next=nullptr;
        U32 code=0;
        if constexpr(policy&1){
            if(last && last<=at-floor && MEM_readLE32(p+1-last)==U32(word>>8)){
                left=p+1;
                next=p+5+ZSTD_count(p+5,p+5-last,end);
                code=REPCODE1_TO_OFFBASE;
            }
        }
        U32 other=0;
        if constexpr(!(policy&2)){
            auto k=small(word);other=narrow[k];narrow[k]=at;
        }
        if(!next && hit(candidate)){
            auto from=base+candidate;
            next=p+8+ZSTD_count(p+8,from+8,end);
            older=last;last=at-candidate;code=OFFSET_TO_OFFBASE(last);
            while(left>anchor && from>lower && left[-1]==from[-1]){--left;--from;}
        }
        if constexpr(!(policy&1)){
            if(!next && last && last<=at-floor && MEM_readLE32(p+1-last)==U32(word>>8)){
                left=p+1;
                next=p+5+ZSTD_count(p+5,p+5-last,end);
                code=REPCODE1_TO_OFFBASE;
            }
        }
        if(!next){
            if constexpr(policy&2){
                auto k=small(word);other=narrow[k];narrow[k]=at;
            }
            if(!valid(other) || MEM_readLE32(base+other)!=U32(word)){
                const auto step=1+((p-anchor)>>8);
                if(end-p<=step)break;
                p+=step;
                continue;
            }
            auto from=base+other;
            next=p+4+ZSTD_count(p+4,from+4,end);
            if constexpr(policy&4){
                auto look=MEM_readLE64(p+1);
                auto f=wide[big(look)];
                if(f>floor && f<=at && MEM_readLE64(base+f)==look){
                    auto alt=p+9+ZSTD_count(p+9,base+f+8,end);
                    if(alt-next>1){next=alt;left=p+1;from=base+f;}
                }
            }
            older=last;last=U32(left-from);code=OFFSET_TO_OFFBASE(last);
            while(left>anchor && from>lower && left[-1]==from[-1]){--left;--from;}
        }
        if(left==anchor)ZSTD_storeSeqOnly(seq,0,code,size_t(next-left));
        else ZSTD_storeSeq(seq,size_t(left-anchor),anchor,end,code,size_t(next-left));
        anchor=next;
        if(end-anchor>=8){
            if constexpr(!(policy&8))index(p+2);
            if constexpr(policy&16)index(p+1);
            wide[big(MEM_readLE64(anchor-2))]=U32(anchor-2-base);
            narrow[small(MEM_readLE64(anchor-1))]=U32(anchor-1-base);
            while(end-anchor>=8 && older && older<=size_t(anchor-lower) &&
                  MEM_readLE32(anchor)==MEM_readLE32(anchor-older)){
                size_t run=4+ZSTD_count(anchor+4,anchor+4-older,end);
                index(anchor);
                ZSTD_storeSeqOnly(seq,0,REPCODE1_TO_OFFBASE,run);
                std::swap(last,older);anchor+=run;
            }
        }
        p=anchor;
    }
    rep[0]=last;rep[1]=older;
    return size_t(end-anchor);
}
template<unsigned bits>
size_t choose(ZSTD_MatchState_t* m,SeqStore_t* s,U32* r,const void* p,size_t n){
#ifdef GAP_TEST
#ifdef GAP_FINAL
    if constexpr(bits==15)return front<bits,4,26>(m,s,r,p,n);
    else switch(orbitMode&~128u){
        case 16427:return front<bits,4,0,11>(m,s,r,p,n);
        case 16482:return front<bits,4,0,34>(m,s,r,p,n);
        case 16503:return front<bits,4,0,55>(m,s,r,p,n);
        default:return front<bits,4>(m,s,r,p,n);
    }
#else
    if(orbitMode&16384){
        if constexpr(bits==15)return front<bits,4,26>(m,s,r,p,n);
        else switch(orbitMode&31){
#ifdef GAP_MARK
#define STRIDE_CASE(i) case i:return front<bits,4,0,32+i>(m,s,r,p,n)
#else
#define STRIDE_CASE(i) case i:return front<bits,4,0,i>(m,s,r,p,n)
#endif
            STRIDE_CASE(0);STRIDE_CASE(1);STRIDE_CASE(2);STRIDE_CASE(3);
            STRIDE_CASE(4);STRIDE_CASE(5);STRIDE_CASE(6);STRIDE_CASE(7);
            STRIDE_CASE(8);STRIDE_CASE(9);STRIDE_CASE(10);STRIDE_CASE(11);
            STRIDE_CASE(12);STRIDE_CASE(13);STRIDE_CASE(14);STRIDE_CASE(15);
            STRIDE_CASE(16);STRIDE_CASE(17);STRIDE_CASE(18);STRIDE_CASE(19);
            STRIDE_CASE(20);STRIDE_CASE(21);STRIDE_CASE(22);STRIDE_CASE(23);
            STRIDE_CASE(24);STRIDE_CASE(25);STRIDE_CASE(26);STRIDE_CASE(27);
            STRIDE_CASE(28);STRIDE_CASE(29);STRIDE_CASE(30);STRIDE_CASE(31);
#undef STRIDE_CASE
        }
    }
    if(orbitMode==570 && bits==15)return front<bits,4,26>(m,s,r,p,n);
    return front<bits,4>(m,s,r,p,n);
#endif
#else
    if(orbitMode&8192){
        if constexpr(bits==15)switch(orbitMode&31){
#define ADDRESS_CASE(i) case i:return shortSearch<bits,32+i>(m,s,r,p,n)
            ADDRESS_CASE(0);ADDRESS_CASE(1);ADDRESS_CASE(2);ADDRESS_CASE(3);
            ADDRESS_CASE(4);ADDRESS_CASE(5);ADDRESS_CASE(6);ADDRESS_CASE(7);
            ADDRESS_CASE(8);ADDRESS_CASE(9);ADDRESS_CASE(10);ADDRESS_CASE(11);
#undef ADDRESS_CASE
        }
        return front<bits,4>(m,s,r,p,n);
    }
    if(orbitMode&4096){
        if constexpr(bits==15)switch(orbitMode&31){
#define SHORT_CASE(i) case i:return shortSearch<bits,i>(m,s,r,p,n)
            SHORT_CASE(0);SHORT_CASE(1);SHORT_CASE(2);SHORT_CASE(3);
            SHORT_CASE(4);SHORT_CASE(5);SHORT_CASE(6);
            SHORT_CASE(7);SHORT_CASE(8);SHORT_CASE(9);SHORT_CASE(10);
            SHORT_CASE(11);SHORT_CASE(12);
            SHORT_CASE(21);SHORT_CASE(22);SHORT_CASE(23);SHORT_CASE(24);
            SHORT_CASE(25);SHORT_CASE(26);SHORT_CASE(27);SHORT_CASE(28);
#ifdef SHORT_VECTOR
            SHORT_CASE(13);SHORT_CASE(14);SHORT_CASE(15);SHORT_CASE(16);
            SHORT_CASE(17);SHORT_CASE(18);SHORT_CASE(19);SHORT_CASE(20);
#endif
#undef SHORT_CASE
        }
        return front<bits,4>(m,s,r,p,n);
    }
    if(orbitMode&512){
        if constexpr(bits==17)if(orbitMode==2618)return front<bits,4,26>(m,s,r,p,n);
        if constexpr(bits==15)if(orbitMode&1024)switch(orbitMode&7){
#define GAP(i) case i:return front<bits,4,32+i>(m,s,r,p,n)
            GAP(2);GAP(3);GAP(4);GAP(5);GAP(6);GAP(7);
#undef GAP
        }
        if constexpr(bits==15)switch(orbitMode&31){
#define LEAD(i) case i:return front<bits,4,i>(m,s,r,p,n)
            LEAD(1);LEAD(2);LEAD(3);LEAD(4);LEAD(5);LEAD(6);LEAD(7);
            LEAD(8);LEAD(9);LEAD(10);LEAD(11);LEAD(12);LEAD(13);
            LEAD(17);LEAD(18);LEAD(19);LEAD(20);LEAD(21);LEAD(22);LEAD(23);
            LEAD(24);LEAD(25);LEAD(26);LEAD(27);LEAD(28);LEAD(29);LEAD(30);LEAD(31);
#undef LEAD
        }
        return front<bits,4>(m,s,r,p,n);
    }
    if(orbitMode&128)switch(orbitMode&31){
#define FRONT(i) case i:return front<bits,i>(m,s,r,p,n)
        FRONT(0);FRONT(1);FRONT(2);FRONT(3);FRONT(4);FRONT(5);FRONT(6);FRONT(7);
        FRONT(8);FRONT(9);FRONT(12);FRONT(13);FRONT(16);FRONT(17);FRONT(20);FRONT(21);
        FRONT(24);FRONT(25);FRONT(28);FRONT(29);
#undef FRONT
    }
    if(orbitMode&64)switch(orbitMode&15){
#define DENSE(i) case i:return dense<bits,i>(m,s,r,p,n)
        DENSE(0);DENSE(1);DENSE(2);DENSE(3);DENSE(4);DENSE(5);DENSE(6);DENSE(7);
        DENSE(8);DENSE(9);DENSE(10);DENSE(11);
#undef DENSE
    }
    switch(orbitMode&31){
#define ORBIT(i) case i:return find<bits,i>(m,s,r,p,n)
    ORBIT(1);ORBIT(2);ORBIT(3);ORBIT(4);ORBIT(5);ORBIT(6);ORBIT(7);
    ORBIT(8);ORBIT(10);ORBIT(12);ORBIT(14);ORBIT(16);ORBIT(20);ORBIT(21);ORBIT(22);
#undef ORBIT
    default:return find<bits,0>(m,s,r,p,n);
    }
#endif
}
inline size_t run(ZSTD_MatchState_t* m,SeqStore_t* s,U32* r,const void* p,size_t n){
    return m->cParams.hashLog==15?choose<15>(m,s,r,p,n):choose<17>(m,s,r,p,n);
}
}
