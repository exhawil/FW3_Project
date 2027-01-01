#pragma once
#include <cstdint>
#include <cstring>
#include <bit>
#include <immintrin.h>
#include "fold.hpp"
#if defined(CMD_TIER) && CMD_TIER && !defined(LINK_TICKET)
#error Tier-coded Slot output needs the corresponding length classifier.
#endif
#ifdef LINK_TICKET
#include "ticket.hpp"
static_assert(LINK_SLOT==2 && folded::selected==3 && LINK_TICKET<32768);
#endif
namespace linked {
using U=uint32_t;
constexpr U limit=131072/3;
// Private per-block commands. The prefix limit is 4 MiB, so explicit
// distances leave room for both high length bits. Match base excludes 3.
struct Record{U word;uint16_t gap,base;};
static_assert(sizeof(Record)==8);
struct Tape{
#if LINK_SLOT==2
    struct Symbol{U residual;BYTE l,m,d,len;};
    Symbol tokens[limit];
#ifdef CMD_CHANNEL
    U freq[448],a,b,c,extra;
#elif defined(CMD_JOINT)
    U freq[416],a,b,c,extra;
#else
    U freq[320],a,b,c,extra;
#endif
    // A residual wider than 32 bits needs at least 11 length bits.
    // At least one length consumes 64 or more bytes of this block.
    U high[131072/64];
#else
    Record data[limit];
#endif
    U size;
};
extern "C" Tape* beginTape(const SeqStore_t*);
inline void put(Tape* t,U gap,U distance,U length){
#ifdef LINK_TICKET
    ticket::put<LINK_TICKET>(t,gap,distance,length);
#else
    U base=length-3;
#if LINK_SLOT==2
    U l=ZSTD_LLcode(gap),m=ZSTD_MLcode(base);
    U r=distance==t->c?3:distance+3;
    if(distance==t->b)r=2;
    if(distance==t->a)r=1;
    if((distance!=t->a)&(distance!=t->b))t->c=t->b;
    if(distance!=t->a)t->b=t->a;
    t->a=distance;
    U d=std::bit_width(r)-1,L=LL_bits[l],P=ML_bits[m];
    using Code=folded::Code<folded::selected>;
    static_assert(Code::symbols<=32);
    U width=d;
    if constexpr(folded::selected>1){
        width=r>Code::direct?d:0;
        d=r>Code::direct?d+Code::bias:r-1;
    }
    U count=L+P+width;
    ++t->freq[l];++t->freq[64+64*(l!=0)+m];
    ++t->freq[192+32*(l<3?l:3)+d];
    uint64_t x=_bzhi_u32(gap,L)|(uint64_t(_bzhi_u32(base,P))<<L)
              |(uint64_t(folded::selected>1?_bzhi_u32(r,width):r-(1u<<d))<<(L+P));
    t->tokens[t->size++]={U(x),BYTE(l),BYTE(m),BYTE(d),BYTE(count)};
    if(count>32)[[unlikely]]t->high[t->extra++]=U(x>>32);
#else
    t->data[t->size++]={distance|((gap>>16)<<30)|((base>>16)<<31),uint16_t(gap),uint16_t(base)};
#endif
#endif
}
inline void literals(SeqStore_t* seq,const BYTE* start,const BYTE* end,size_t n){
    if(size_t(end-start)-n>=WILDCOPY_OVERLENGTH){
        ZSTD_copy16(seq->lit,start);
        if(n>16)ZSTD_wildcopy(seq->lit+16,start+16,n-16,ZSTD_no_overlap);
    }else if(n)std::memcpy(seq->lit,start,n);
    seq->lit+=n;
}
}
