// AST literal writer for pinned Zstd Huffman tables on little-endian x64.
// Success must be byte-identical to HUF_compress4X_usingCTable.
#include <bit>
#include <cstdint>
#include <cstring>
extern "C" {
#include "common/huf.h"
}
namespace {
using Word=std::uint64_t;
static_assert(sizeof(HUF_CElt)==8 && HUF_TABLELOG_MAX<=12 &&
              std::endian::native==std::endian::little);
inline unsigned width(Word entry) {return unsigned(entry)&63u;}

// Code bits are left aligned. Their lengths occupy the low byte.
// Up to 56 new bits plus 7 residual bits fit in a word. The highest
// occupied length bit is bit 3, and codes never touch the low 32 bits.
template<unsigned k>
inline Word group(const BYTE* p,const HUF_CElt* table,unsigned& n) {
    const Word code=table[*p];
    n+=unsigned(code);
    if constexpr(k==1)return code;
    else return (group<k-1>(p+1,table,n)>>width(code))|code;
}

template<unsigned k,bool roomy>
size_t stream(BYTE* dst,size_t cap,const BYTE* src,size_t n,const HUF_CElt* table) {
    if(cap<=8)return 0;
    Word bits=0;
    auto pack=[&](const BYTE* input) {
        unsigned tail=0,head=0;
        const Word x=group<k/2>(input,table,head);
        const Word y=group<k-k/2>(input+k/2,table,tail);
        const auto length=head+tail;
        const auto packed=(y>>head)|x;
        bits=(bits>>length)|(packed&~Word(15));
        return length;
    };
    size_t pos=0;
    unsigned count=0;
    if constexpr(k==5 && roomy) {
        // Logs 10 and 11 dominate mixed inputs. The absolute position
        // fits in 32 bits (at most 32768 symbols). Only residual bits
        // contribute to this word, even after many complete groups.
        unsigned total=0;
        auto append=[&](const BYTE* input) {
            const auto length=pack(input);
            const auto pending=(total&7)+length;
            const auto at=total/8;
            total+=length;
            const Word bytes=bits>>((0u-pending)&63);
            std::memcpy(dst+at,&bytes,8);
        };
        while(n>=3*k) {
            n-=3*k;
            append(src+n+2*k);
            append(src+n+k);
            append(src+n);
        }
        pos=total/8;
        count=total&7;
    }
    while(n>=k) {
        n-=k;
        count+=pack(src+n);
        if constexpr(!roomy)if(pos>cap-8)return 0;
        const Word bytes=bits>>((64-count)&63);
        std::memcpy(dst+pos,&bytes,8);
        pos+=count/8;
        count&=7;
    }
    while(n) {
        const auto entry=table[src[--n]];
        bits=(bits>>width(entry))|entry;
        count+=width(entry);
    }
    bits=(bits>>1)|(Word(1)<<63);
    ++count;
    if(pos+count/8>=cap-8)return 0;
    const Word last=bits>>(64-count);
    std::memcpy(dst+pos,&last,8);
    return pos+(count+7)/8;
}
template<bool roomy>
auto selectStream(unsigned log) {
    return log<=7?stream<8,roomy>:log==8?stream<7,roomy>:log==9?stream<6,roomy>:
           log<=11?stream<5,roomy>:stream<4,roomy>;
}
}

extern "C" size_t ast_literal_bits(void* dst,size_t cap,const void* src,size_t n,
                                   const HUF_CElt* table,int) {
    if(n<12 || n>131072 || cap<17)return 0;
    const auto* in=static_cast<const BYTE*>(src);
    auto* out=static_cast<BYTE*>(dst);
    const auto step=(n+3)/4;
    size_t used=6;
    const auto log=unsigned(*table)&255;
    // The table log bounds every code. Reserve a full trailing word
    // for unaligned stores and keep the end marker check in both paths.
    const size_t bound=8+(step*log+7)/8;
    const auto fast=selectStream<true>(log);
    const auto checked=selectStream<false>(log);
    for(unsigned lane=0;lane<4;++lane) {
        const auto write=cap-used>=bound?fast:checked;
        const auto len=write(out+used,cap-used,in+lane*step,lane<3?step:n-3*step,table+1);
        if(!len || len>65535)return 0;
        if(lane<3) {
            out[2*lane]=BYTE(len);
            out[2*lane+1]=BYTE(len>>8);
        }
        used+=len;
    }
    return used;
}
