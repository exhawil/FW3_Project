#pragma once
#include <bit>
#include <cstdint>
#include <cstring>
#include <immintrin.h>

// a starts just after a verified prefix. b may overlap a and always
// precedes it in the same frame. No padding or speculative tail loads.
namespace matchend {
using Byte=unsigned char;
template<unsigned width> inline unsigned span(const Byte* a,const Byte* b){
    if constexpr(width==8){
        uint64_t x,y;
        std::memcpy(&x,a,8);std::memcpy(&y,b,8);
        return std::countr_zero(x^y)/8;
    }else if constexpr(width==16){
        auto x=_mm_loadu_si128(reinterpret_cast<const __m128i*>(a));
        auto y=_mm_loadu_si128(reinterpret_cast<const __m128i*>(b));
        return std::countr_zero(0x1ffffu^unsigned(_mm_movemask_epi8(_mm_cmpeq_epi8(x,y))));
    }else{
        static_assert(width==32);
        auto x=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(a));
        auto y=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(b));
        return std::countr_zero(~unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(x,y))));
    }
}
inline const Byte* suffix(const Byte* a,const Byte* b,const Byte* end){
    while(end-a>=32){
        unsigned n=span<32>(a,b);
        if(n!=32)return a+n;
        a+=32;b+=32;
    }
    while(end-a>=8){
        unsigned n=span<8>(a,b);
        if(n!=8)return a+n;
        a+=8;b+=8;
    }
    while(a<end && *a==*b){++a;++b;}
    return a;
}
__declspec(noinline) inline const Byte* rare(const Byte* a,const Byte* b,const Byte* end){
    return suffix(a,b,end);
}
template<unsigned mode> inline const Byte* find(const Byte* a,const Byte* b,const Byte* end){
    static_assert(mode>=1 && mode<=8);
    constexpr unsigned width=mode>=7?64:8u<<((mode-1)%3);
    if(end-a>=width){
        if constexpr(mode==8){
            // One bit per equal byte. Test all 64 bits, then find the
            // mismatch with one bit scan only on the terminating chunk.
            auto equal=[](const Byte* x,const Byte* y){
                auto u=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(x));
                auto v=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(y));
                return uint32_t(_mm256_movemask_epi8(_mm256_cmpeq_epi8(u,v)));
            };
            uint64_t mask=equal(a,b)|(uint64_t(equal(a+32,b+32))<<32);
            if(~mask)return a+std::countr_zero(~mask);
        }else if constexpr(width==64){
            const unsigned lo=span<32>(a,b),hi=span<32>(a+32,b+32);
            if((lo&hi)!=32)return a+(lo==32?32+hi:lo);
        }else{
            unsigned n=span<width>(a,b);
            if(n!=width)return a+n;
        }
        a+=width;b+=width;
    }
    if constexpr(mode>=4)return rare(a,b,end);
    return suffix(a,b,end);
}
}
