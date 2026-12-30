#pragma once
#include "engine.hpp"
#include <bit>
#include <cstring>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace fw3::ast::engine::research {
inline bool wantsLocalMatches(Input src) noexcept {
    using Size=std::size_t;
    constexpr auto localMinimum=Engine::localMinimum;
    if(src.size()<localMinimum || src.size()>limit)return false;
    // Probe short offsets at staggered positions. A fixed power-of-two
    // step would repeatedly hit the same field of a packed record.
    constexpr Size window=1024, samples=32, jitter=2048;
    static_assert((localMinimum-window-8)/samples>=jitter);
    const Size step=(src.size()-window-8)/samples;
    const Byte* const base=src.data();
    Size distance=0;
    unsigned hits=0,reused=0;
    for(Size i=0;i<samples;++i) {
        // Sample both halves before abandoning an empty search.
        if(i==12 && !hits)return false;
        const auto slot=(i*13)%samples;
        const auto p=base+window+slot*step+((i*613+187)%jitter);
        if(distance && !std::memcmp(p,p-distance,8)) {
            ++hits;
            ++reused;
            continue;
        }
        const auto find=[&]() -> Size {
#if defined(__SSE2__) || defined(_M_X64)
            // Check both ends of 16 candidate keys at once. The last
            // load ends at p+6, within the sampled eight-byte key.
            const auto a=_mm_set1_epi8(char(*p)),b=_mm_set1_epi8(char(p[7]));
            for(auto q=p-window;q<p;q+=16) {
                const auto x=_mm_loadu_si128(reinterpret_cast<const __m128i*>(q));
                const auto y=_mm_loadu_si128(reinterpret_cast<const __m128i*>(q+7));
                auto mask=unsigned(_mm_movemask_epi8(_mm_and_si128(
                    _mm_cmpeq_epi8(x,a),_mm_cmpeq_epi8(y,b))));
                for(;mask;mask&=mask-1) {
                    auto hit=q+std::countr_zero(mask);
                    if(!std::memcmp(hit,p,8))return Size(p-hit);
                }
            }
#else
            for(auto q=p-window;q<p;++q)
                if(!std::memcmp(q,p,8))return Size(p-q);
#endif
            return 0;
        };
        if(auto offset=find()) {
            distance=offset;
            ++hits;
            // Multiple different offsets favor an explicit run list.
            if(hits-reused>=3)return true;
        }
    }
    // Preserve the direct-token path for a short period. The reference
    // scan and encoder still check every byte of a proposed copy.
    return hits && (reused<23 || (!std::memcmp(base,base+distance,8) &&
        !std::memcmp(base+src.size()-8,base+src.size()-8-distance,8)));
}
}
