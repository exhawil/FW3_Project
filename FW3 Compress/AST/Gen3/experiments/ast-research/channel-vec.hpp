#pragma once
#include <cstdint>
#include <immintrin.h>
namespace channel {
using U=uint32_t;
// 0 <= x <= total <= 43690. The numerator fits exactly in 24 bits.
// Below 256, adjacent floats differ by at most 1/65536. Any noninteger
// rational here is at least 1/43690 away from the next integer. At and
// above 256 the true quotient is at most 256.5. Truncation is exact.
inline __m256i normalize8(__m256i x,U total){
    auto num=_mm256_add_epi32(_mm256_slli_epi32(x,8),_mm256_set1_epi32(total/2));
    auto value=_mm256_div_ps(_mm256_cvtepi32_ps(num),_mm256_set1_ps(float(total)));
    auto occupied=_mm256_min_epu32(x,_mm256_set1_epi32(1));
    return _mm256_max_epu32(_mm256_cvttps_epi32(value),occupied);
}
template<U K>inline U normalize(U* freq,U total){
    __m256i sum=_mm256_setzero_si256();
    for(U j=0;j+8<=K;j+=8){
        auto p=reinterpret_cast<__m256i*>(freq+j);
        auto v=normalize8(_mm256_loadu_si256(p),total);
        _mm256_storeu_si256(p,v);sum=_mm256_add_epi32(sum,v);
    }
    if constexpr(K%8){
        auto mask=_mm256_cmpgt_epi32(_mm256_set1_epi32(K%8),_mm256_setr_epi32(0,1,2,3,4,5,6,7));
        auto p=reinterpret_cast<int*>(freq+K-K%8);
        auto v=normalize8(_mm256_maskload_epi32(p,mask),total);
        _mm256_maskstore_epi32(p,mask,v);sum=_mm256_add_epi32(sum,v);
    }
    auto pair=_mm_add_epi32(_mm256_castsi256_si128(sum),_mm256_extracti128_si256(sum,1));
    pair=_mm_add_epi32(pair,_mm_srli_si128(pair,8));
    return U(_mm_cvtsi128_si32(_mm_add_epi32(pair,_mm_srli_si128(pair,4))));
}
}
