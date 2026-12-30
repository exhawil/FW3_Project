#pragma once
extern "C" {
#include "compress/zstd_double_fast.h"
}
#include <immintrin.h>
#include <bit>

namespace fw3::ast::engine::detail {
// Both spans are in the same prefix. The earlier span can overlap the later one.
static __forceinline __m128i same16(const BYTE* a,const BYTE* b) {
    return _mm_cmpeq_epi8(_mm_loadu_si128(reinterpret_cast<const __m128i*>(a)),
                           _mm_loadu_si128(reinterpret_cast<const __m128i*>(b)));
}
// Keep the loop out of the inlined match sites. Retain both comparison
// vectors for the mismatch case so the input need not be loaded a second time.
static __declspec(noinline) size_t countRemainder(const BYTE* p,const BYTE* q,const BYTE* end) {
    const BYTE* const start=p;
    while(end-p>=32) {
        const auto a=same16(p,q), b=same16(p+16,q+16);
        if(_mm_movemask_epi8(_mm_and_si128(a,b))!=0xffff) {
            const unsigned mask=unsigned(_mm_movemask_epi8(a)) |
                                (unsigned(_mm_movemask_epi8(b))<<16);
            return size_t(p-start)+std::countr_one(mask);
        }
        p+=32;
        q+=32;
    }
    if(end-p>=8)return size_t(p-start)+ZSTD_count(p,q,end);
    while(p<end && *p==*q) {
        ++p;
        ++q;
    }
    return size_t(p-start);
}

static __forceinline size_t prefixLength(const BYTE* p,const BYTE* q,const BYTE* end) {
    const BYTE* const start=p;
    if(end-p>=16) {
        const unsigned diff=unsigned(_mm_movemask_epi8(same16(p,q)))^0xffffu;
        if(diff)return std::countr_zero(diff);
        p+=16;
        q+=16;
    }
    return size_t(p-start)+countRemainder(p,q,end);
}
} // namespace fw3::ast::engine::detail
