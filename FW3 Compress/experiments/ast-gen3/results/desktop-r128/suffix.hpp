#pragma once
#include <immintrin.h>
#include <cstdint>
namespace choice {
using U=uint32_t;
// At most 4 MiB of sampled input. Prefer the lowest byte on ties.
inline U best(const U* a){
    __m256i best=_mm256_setzero_si256();
    auto tie=_mm256_setr_epi32(255,254,253,252,251,250,249,248);
    for(U i=0;i<256;i+=8){
        auto x=_mm256_loadu_si256((const __m256i*)(a+i));
        best=_mm256_max_epu32(best,_mm256_or_si256(_mm256_slli_epi32(x,8),tie));
        tie=_mm256_sub_epi32(tie,_mm256_set1_epi32(8));
    }
    auto r=_mm_max_epu32(_mm256_castsi256_si128(best),_mm256_extracti128_si256(best,1));
    r=_mm_max_epu32(r,_mm_srli_si128(r,8));
    r=_mm_max_epu32(r,_mm_srli_si128(r,4));
    return 255-(U(_mm_cvtsi128_si32(r))&255);
}
}
