#pragma once
#include <array>
#include <bit>
#include <cstdint>
#include <immintrin.h>
namespace stripe {
using U=uint32_t;
using B=uint8_t;
constexpr U rev(U n,U bits){
    U out=0;
    for(U i=0;i<bits;++i){out=2*out+(n&1);n>>=1;}
    return out;
}
struct alignas(16) Row{B b[16];};
// One row per residue and length. In decoder order the upper four
// bits are fixed, and the low four bits come from one of two tiles.
inline constexpr auto row=[]{
    std::array<Row,256> a{};
    for(U h=0;h<16;++h)for(U n=1;n<=16;++n){
        U k=0;
        for(U j=0;j<16;++j){
            U x=rev(j,4);
            if(((x-h)&15)<n)a[16*h+n-1].b[k++]=B(16*j+(x<h?15:0));
        }
        if(k!=n)throw "row";
    }
    return a;
}();
inline constexpr auto high=[]{
    std::array<uint16_t,16> a{};
    for(U i=0;i<16;++i){
        U x=rev(i,4),y=rev(i+1,4);
        a[i]=uint16_t(x*256+(240|(x^y)));
    }
    return a;
}();
inline __m128i group(U h,U n){
    auto x=_mm_load_si128((const __m128i*)&row[16*(h&15)+n-1]);
    U m=high[h>>4];
    return _mm_xor_si128(_mm_and_si128(x,_mm_set1_epi8(char(m))),_mm_set1_epi8(char(m>>8)));
}
// Split on low source bits. The outputs of the subintervals are
// consecutive stripes. Each has at most 16 elements and at least 8.
template<U bits>inline void parts(uint16_t* out,U h,U n){
    constexpr U lanes=1u<<bits;
    for(U j=0;j<lanes;++j){
        U base=h+(lanes-1-rev(j,bits));
        U first=base>>bits,len=((base+n)>>bits)-first;
        auto v=_mm256_cvtepu8_epi16(group(first,len));
        auto w=_mm256_or_si256(_mm256_srli_epi16(v,bits),_mm256_set1_epi16(short(256+(j<<(8-bits)))));
        _mm256_storeu_si256((__m256i*)out,w);
        out+=len;
    }
}
// The owner supplies 15 spare words. Stores overlap only future
// writes. The next symbol always rewrites its entire live interval.
template<unsigned mode=0>inline void emit(uint16_t* out,U h,U n){
    if constexpr(mode&1)if(n==1){*out=uint16_t(256+rev(h,8));return;}
    if(n<=16){
        auto v=_mm256_cvtepu8_epi16(group(h,n));
        _mm256_storeu_si256((__m256i*)out,_mm256_or_si256(v,_mm256_set1_epi16(256)));return;
    }
    if(n<=32)return parts<1>(out,h,n);
    if(n<=64)return parts<2>(out,h,n);
    if(n<=128)return parts<3>(out,h,n);
    parts<4>(out,h,n);
}
}
