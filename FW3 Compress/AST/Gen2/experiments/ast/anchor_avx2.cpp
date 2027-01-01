#include "ast.hpp"
#include <bit>
#include <cstring>
#include <immintrin.h>

namespace fw3::ast::detail {
// The second half is often unnecessary on text. Keep both reads within
// the supplied window, including the last unaligned input page.
const Byte* locateAnchor256(const Byte* p,std::size_t n,Byte value) noexcept {
    const auto key=_mm256_set1_epi8(static_cast<char>(value));
    auto mask=[&](const Byte* at) {
        const auto v=_mm256_loadu_si256(reinterpret_cast<const __m256i*>(at));
        return unsigned(_mm256_movemask_epi8(_mm256_cmpeq_epi8(key,v)));
    };
    while(n>=64) {
        if(auto m=mask(p))return p+std::countr_zero(m);
        if(auto m=mask(p+32))return p+32+std::countr_zero(m);
        p+=64;
        n-=64;
    }
    if(n>=32) {
        if(auto m=mask(p))return p+std::countr_zero(m);
        p+=32;
        n-=32;
    }
    return n?static_cast<const Byte*>(std::memchr(p,value,n)):nullptr;
}
}
