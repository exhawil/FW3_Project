#pragma once
#if defined(__AVX2__) && !defined(__CUDACC__) && !defined(G4_REFERENCE)
#include "cloud.hpp"
#include <immintrin.h>
namespace g4 {
struct Mass16 {
    __m256i lo,hi;
    Mass16 prev() const {
        const auto a=_mm256_permute2x128_si256(lo,lo,0x08);
        const auto b=_mm256_permute2x128_si256(lo,hi,0x21);
        return {_mm256_alignr_epi8(lo,a,12),_mm256_alignr_epi8(hi,b,12)};
    }
    Mass16 next() const {
        const auto a=_mm256_permute2x128_si256(lo,hi,0x21);
        const auto b=_mm256_permute2x128_si256(hi,hi,0x81);
        return {_mm256_alignr_epi8(a,lo,4),_mm256_alignr_epi8(b,hi,4)};
    }
    Mass16 times(__m256i m) const {return {_mm256_mullo_epi32(lo,m),_mm256_mullo_epi32(hi,m)};}
    Mass16 add(Mass16 m) const {return {_mm256_add_epi32(lo,m.lo),_mm256_add_epi32(hi,m.hi)};}
    Mass16 shrink(u32 shift) const {
        const auto s=_mm_cvtsi32_si128(int(shift));
        return {_mm256_srl_epi32(lo,s),_mm256_srl_epi32(hi,s)};
    }
    __m256i fold() const {return _mm256_add_epi32(lo,hi);}
    Mass16 select(Mass16 mask) const {return {_mm256_and_si256(lo,mask.lo),_mm256_and_si256(hi,mask.hi)};}
    u32 max() const {
        const auto x=_mm256_max_epu32(lo,hi);
        auto y=_mm_max_epu32(_mm256_castsi256_si128(x),_mm256_extracti128_si256(x,1));
        y=_mm_max_epu32(y,_mm_shuffle_epi32(y,0x4e));
        return u32(_mm_cvtsi128_si32(_mm_max_epu32(y,_mm_shuffle_epi32(y,0xb1))));
    }
};
inline __m128i twoSums(__m256i a,__m256i b) {
    const auto s=_mm256_hadd_epi32(a,b);
    const auto q=_mm256_hadd_epi32(s,s);
    return _mm_add_epi32(_mm256_castsi256_si128(q),_mm256_extracti128_si256(q,1));
}
template<bool encode,class IO,class X>
inline void track16(Cloud<16> &c,IO &io,X &x,Arc arc) {
    const auto [skip,insert,flip]=c.rule;
    const u32 equal=256-skip-2*insert-2*flip;
    const auto zero=_mm256_setzero_si256();
    const auto left=_mm256_setr_epi32(1,2,4,8,16,32,64,128),right=_mm256_slli_epi32(left,8);
    const auto eq=_mm256_set1_epi32(equal),sk=_mm256_set1_epi32(skip);
    const auto fl=_mm256_set1_epi32(flip),ins=_mm256_set1_epi32(insert);
    Mass16 mass{_mm256_loadu_si256(reinterpret_cast<const __m256i*>(c.mass+1)),
                _mm256_loadu_si256(reinterpret_cast<const __m256i*>(c.mass+9))};
    for(u32 pos=arc.start;pos<arc.start+arc.size;++pos) {
        const auto word=_mm256_set1_epi32(u32(x.at(c.begin)));
        const Mass16 mask{_mm256_cmpeq_epi32(_mm256_and_si256(left,word),zero),
                          _mm256_cmpeq_epi32(_mm256_and_si256(right,word),zero)};
        const auto fixed=mass.times(eq).add(mass.prev().times(sk));
        const auto both=mass.times(fl).add(mass.next().times(ins));
        const auto prob=twoSums(fixed.select(mask).add(both).fold(),fixed.add(both).add(both).fold());
        const u32 z=u32(_mm_cvtsi128_si32(prob)),n=u32(_mm_extract_epi32(prob,1));
        require(n>0);
        const auto f=std::clamp(u32((u64(z)*scale+n/2)/n),1u,scale-1);
        u32 bit;
        if constexpr(encode) {
            bit=u32(x.w[pos>>6]>>(pos&63))&1;
            io.events.push_back(u16(f+(bit<<probBits)));
        } else {bit=io.ans.pop(f,io.r);x.put(bit,1);}
        const auto invert=_mm256_set1_epi32(-int(bit));
        const Mass16 pick{_mm256_xor_si256(mask.lo,invert),_mm256_xor_si256(mask.hi,invert)};
        mass=fixed.select(pick).add(both);
        const auto halves=twoSums(_mm256_blend_epi32(mass.lo,zero,128),_mm256_blend_epi32(mass.hi,zero,1));
        const u32 low=u32(_mm_cvtsi128_si32(halves)),high=u32(_mm_extract_epi32(halves,1));
        const u32 chosen=(bit?n-z:z)/2;
        mass=mass.shrink(std::max(16u,u32(std::bit_width(mass.max())))-16);
        if(high>chosen) {mass=mass.next();c.begin+=2;}
        else if(low>chosen) mass=mass.prev();
        else ++c.begin;
        if(c.begin+16>pos+1) --c.begin;
    }
}
}
#endif
