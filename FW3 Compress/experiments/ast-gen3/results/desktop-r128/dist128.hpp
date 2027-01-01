#pragma once
#include <immintrin.h>
#include <cstdint>
namespace dist128 {
using U=uint32_t;
template<U K>inline void scan(const U* freq,U& total,U& top){
    static_assert(K<=53);
    __m256i sum=_mm256_setzero_si256(),high=sum;
    for(U j=0;j<K;j+=8){
        auto rev=_mm256_sub_epi32(_mm256_set1_epi32(255-j),_mm256_setr_epi32(0,1,2,3,4,5,6,7));
        auto p=reinterpret_cast<const __m256i*>(freq+j);
        __m256i v;
        if(K-j>=8)v=_mm256_loadu_si256(p);
        else v=_mm256_maskload_epi32(reinterpret_cast<const int*>(p),_mm256_cmpgt_epi32(rev,_mm256_set1_epi32(255-K)));
        high=_mm256_max_epu32(high,_mm256_or_si256(rev,_mm256_slli_epi32(v,8)));
        sum=_mm256_add_epi32(sum,v);
    }
    auto a=_mm_add_epi32(_mm256_castsi256_si128(sum),_mm256_extracti128_si256(sum,1));
    auto b=_mm_max_epu32(_mm256_castsi256_si128(high),_mm256_extracti128_si256(high,1));
    a=_mm_add_epi32(a,_mm_srli_si128(a,8));b=_mm_max_epu32(b,_mm_srli_si128(b,8));
    total=U(_mm_cvtsi128_si32(_mm_add_epi32(a,_mm_srli_si128(a,4))));
    top=255u-(U(_mm_cvtsi128_si32(_mm_max_epu32(b,_mm_srli_si128(b,4))))&255u);
}
template<U K>inline U reweight(U* out,const U* in,U total,U scale){
    __m256i sum=_mm256_setzero_si256();
    for(U j=0;j<K;j+=8){
        auto mask=_mm256_cmpgt_epi32(_mm256_set1_epi32(K-j),_mm256_setr_epi32(0,1,2,3,4,5,6,7));
        auto a=reinterpret_cast<const int*>(in+j);
        auto b=reinterpret_cast<int*>(out+j);
        auto x=K-j>=8?_mm256_loadu_si256((const __m256i*)a):_mm256_maskload_epi32(a,mask);
        auto num=_mm256_add_epi32(_mm256_mullo_epi32(x,_mm256_set1_epi32(scale)),_mm256_set1_epi32(total/2));
        auto q=_mm256_div_ps(_mm256_cvtepi32_ps(num),_mm256_set1_ps(float(total)));
        auto v=_mm256_max_epu32(_mm256_cvttps_epi32(q),_mm256_min_epu32(x,_mm256_set1_epi32(1)));
        if(K-j>=8)_mm256_storeu_si256((__m256i*)b,v);
        else _mm256_maskstore_epi32(b,mask,v);
        sum=_mm256_add_epi32(sum,v);
    }
    auto a=_mm_add_epi32(_mm256_castsi256_si128(sum),_mm256_extracti128_si256(sum,1));
    a=_mm_add_epi32(a,_mm_srli_si128(a,8));
    return U(_mm_cvtsi128_si32(_mm_add_epi32(a,_mm_srli_si128(a,4))));
}
}
