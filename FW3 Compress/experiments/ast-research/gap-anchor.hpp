#pragma once
// Sparse-gap positions are selected by data, independent of file names,
// block identity or the distance to an earlier copy. x64 SSE2 experiment.
namespace orbit {
template<unsigned kind>
static __forceinline __m128i markerBytes(const BYTE* p){
    auto x=_mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
    if constexpr(kind>=2){
        auto y=_mm_loadu_si128(reinterpret_cast<const __m128i*>(p+1));
        x=_mm_xor_si128(x,_mm_add_epi8(y,y));
    }
    return x;
}
template<unsigned kind>
static __forceinline U32 markerMask(const BYTE* p){
    auto x=markerBytes<kind>(p);
    auto key=_mm_and_si128(x,_mm_set1_epi8((kind&1)?31:15));
    return U32(_mm_movemask_epi8(_mm_cmpeq_epi8(key,_mm_setzero_si128())));
}
static __forceinline __m128i least(__m128i x){
    x=_mm_min_epu8(x,_mm_srli_si128(x,8));
    x=_mm_min_epu8(x,_mm_srli_si128(x,4));
    x=_mm_min_epu8(x,_mm_srli_si128(x,2));
    x=_mm_min_epu8(x,_mm_srli_si128(x,1));
    return _mm_set1_epi8(char(_mm_cvtsi128_si32(x)));
}
template<unsigned id>
static __forceinline size_t markerStep(const BYTE* p,const BYTE* anchor,const BYTE* end){
    constexpr unsigned kind=id%4;
    constexpr unsigned span=id<4?16:id<8?32:id<12?64:id<16?32:id<20?64:id<24?32:id<28?16:32;
    size_t advance=1;
    if constexpr(id>=12 && id<24)advance=span-((p-anchor)&(span-1));
    if(size_t(end-p)<advance+span+8)return std::min<size_t>(span,end-p);
    const auto q=p+advance;
    if constexpr(id>=20 && id<24){
        // One minimum per bucket. Select the earliest tie.
        auto a=markerBytes<kind>(q),b=markerBytes<kind>(q+16);
        auto salt=_mm_set1_epi8((kind&1)?0x57:0);
        a=_mm_xor_si128(a,salt);b=_mm_xor_si128(b,salt);
        auto key=least(_mm_min_epu8(a,b));
        U32 mask=U32(_mm_movemask_epi8(_mm_cmpeq_epi8(a,key)))|
                 (U32(_mm_movemask_epi8(_mm_cmpeq_epi8(b,key)))<<16);
        return advance+std::countr_zero(mask);
    }
    U64 mask=markerMask<kind>(q);
    if constexpr(span>=32)mask|=U64(markerMask<kind>(q+16))<<16;
    if constexpr(span==64)mask|=(U64(markerMask<kind>(q+32))<<32)|(U64(markerMask<kind>(q+48))<<48);
    if constexpr(id>=24){
        // Also allow a variable, longer stride when no marker is present.
        return mask?advance+std::countr_zero(mask):span+((q[0]^q[span-1])&31);
    }
    return advance+(mask?std::countr_zero(mask):span-1);
}
}
