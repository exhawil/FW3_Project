#pragma once
#include "phrase.hpp"
namespace phrase {
// For each of the three possible incoming overlaps return eight keep
// bits and the number of bytes already consumed from the next group.
// Compute all three cases together, before the previous group retires.
struct Transition {
    U bits[65536];
    // For k positions a result holds k keep bits then two spill bits.
    // Start with the empty suffix for each possible incoming overlap.
    // Prepend a position, leaving shorter suffixes intact until read.
    Transition(){
        bits[0]=(1u<<10)|(2u<<20);
        for(U n=1;n<65536;n*=4){
            for(U j=n;j--;){
                U prev=bits[j];
                U a=prev&1023,b=(prev>>10)&1023,c=prev>>20;
                U common=(a<<11)|(b<<21)|1;
                bits[4*j+3]=common|(c<<1);
                bits[4*j+2]=bits[4*j+1]=common|(b<<1);
                bits[4*j]=common|(a<<1);
            }
        }
    }
};
static const Transition lut;
struct alignas(16) Permute{B indices[16]{};};
inline constexpr auto perm=[](){
    std::array<Permute,256> out{};
    for(U mask=0;mask<256;++mask){
        U at=0;
        for(U j=0;j<8;++j)if((mask>>j)&1){
            out[mask].indices[at++]=B(j*2);
            out[mask].indices[at++]=B(j*2+1);
        }
    }
    return out;
}();
struct Fast {
    uint16_t entries[65536]{};
    void set(const Book& book,bool enable){
        for(U j=0;j<64;++j){
            U key=scan::load(book.prefix+2*j);
            U id=book.index[key];
            if(!id)continue;
            entries[key]=enable?uint16_t(id<=64?0x4000+((id-1)<<8):0xc000+((id-65)<<8)+book.suffix[id-64]):0;
        }
    }
    template<U variant=0>
    U scanWords(const B* v,U n,uint16_t* dst,U* hist)const{
        U t=0,i=0,shift=0;
        for(;i+10<=n;i+=8){
            auto p=v+i;
            __m128i e;
            if constexpr((variant&3)==1){
                auto pairs=_mm_unpacklo_epi8(_mm_loadl_epi64((const __m128i*)p),_mm_loadl_epi64((const __m128i*)(p+1)));
                auto k=_mm256_cvtepu16_epi32(pairs);
                auto adjacent=_mm256_i32gather_epi32((const int*)entries,_mm256_srli_epi32(k,1),4);
                auto shifts=_mm256_and_si256(_mm256_slli_epi32(k,4),_mm256_set1_epi32(16));
                auto ids=_mm256_and_si256(_mm256_srlv_epi32(adjacent,shifts),_mm256_set1_epi32(65535));
                e=_mm_packus_epi32(_mm256_castsi256_si128(ids),_mm256_extracti128_si256(ids,1));
            }else if constexpr((variant&3)==2){
                auto lo=_mm_setr_epi16(entries[scan::load(p)],entries[scan::load(p+1)],
                                       entries[scan::load(p+2)],entries[scan::load(p+3)],0,0,0,0);
                auto hi=_mm_setr_epi16(entries[scan::load(p+4)],entries[scan::load(p+5)],
                                       entries[scan::load(p+6)],entries[scan::load(p+7)],0,0,0,0);
#ifdef __clang__
                __asm__ volatile("" : "+x"(lo),"+x"(hi));
#endif
                e=_mm_unpacklo_epi64(lo,hi);
            }else e=_mm_setr_epi16(entries[scan::load(p)],entries[scan::load(p+1)],
                        entries[scan::load(p+2)],entries[scan::load(p+3)],
                        entries[scan::load(p+4)],entries[scan::load(p+5)],
                        entries[scan::load(p+6)],entries[scan::load(p+7)]);
            auto after=_mm_cvtepu8_epi16(_mm_loadl_epi64((const __m128i*)(p+2)));
            auto plain=_mm_cvtepu8_epi16(_mm_loadl_epi64((const __m128i*)p));
            auto pair=_mm_cmpgt_epi16(e,_mm_setzero_si128());
            auto triple=_mm_cmpeq_epi16(_mm_and_si128(_mm_xor_si128(e,after),_mm_set1_epi16(short(0xc0ff))),_mm_set1_epi16(short(0xc000)));
            U key;
            if constexpr((variant&3)==3){
                // Retain only the high bit of each pair-hit word.
                auto flag=_mm_and_si128(pair,_mm_set1_epi16(short(0x8000)));
                key=U(_mm_movemask_epi8(_mm_or_si128(triple,flag)));
            }else key=U(_mm_movemask_epi8(_mm_or_si128(triple,_mm_slli_epi16(pair,8))));
            U rule=(lut.bits[key]>>shift)&1023;
            shift=10*(rule>>8);
            auto codes=_mm_or_si128(_mm_and_si128(_mm_srli_epi16(e,8),_mm_set1_epi16(63)),_mm_set1_epi16(256));
            auto tokens=_mm_blendv_epi8(plain,codes,_mm_or_si128(triple,pair));
            auto result=_mm_shuffle_epi8(tokens,_mm_load_si128((const __m128i*)perm[rule&255].indices));
            _mm_storeu_si128((__m128i*)(dst+t),result);
            t+=std::popcount(rule&255);
        }
        for(i+=shift/10;i<n;){
            U v16=i+1<n?entries[scan::load(v+i)]:0;
            bool hit=v16 && (v16<32768 || (i+2<n && B(v16)==v[i+2]));
            dst[t++]=uint16_t(hit?256+((v16>>8)&63):v[i]);
            i+=hit?2+(v16>>15):1;
        }
        if constexpr(variant&4){
            alignas(64) U aux[3][alpha]{};
            U j=0;
            for(;j+4<=t;j+=4){
                ++hist[dst[j]];++aux[0][dst[j+1]];++aux[1][dst[j+2]];++aux[2][dst[j+3]];
            }
            for(;j<t;++j)++hist[dst[j]];
            for(U k=0;k<alpha;++k)hist[k]+=aux[0][k]+aux[1][k]+aux[2][k];
        }else for(U j=0;j<t;++j)++hist[dst[j]];
        return t;
    }
};
}
