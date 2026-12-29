#pragma once
#include <emmintrin.h>
#include <cstdint>

namespace edit {
inline __m128i packed_alpha16(const std::uint32_t* pixels) {
    const auto alpha=[&](int offset) {
        return _mm_srli_epi32(_mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels+offset)),24);
    };
    return _mm_packus_epi16(_mm_packs_epi32(alpha(0),alpha(4)),_mm_packs_epi32(alpha(8),alpha(12)));
}

// Each alpha is broadcast to the four channels of its unpacked BGRA pixel.
inline __m128i bgra16_alpha(__m128i channels) {
    auto alpha=_mm_shufflelo_epi16(channels,_MM_SHUFFLE(3,3,3,3));
    return _mm_shufflehi_epi16(alpha,_MM_SHUFFLE(3,3,3,3));
}

// Exact rounded division by 255 for 16-bit channel products up to 255 * 255.
inline __m128i round_bgra16_div255(__m128i product) {
    const auto biased=_mm_add_epi16(product,_mm_set1_epi16(128));
    return _mm_srli_epi16(_mm_add_epi16(biased,_mm_srli_epi16(biased,8)),8);
}

inline __m128i multiply_alpha32(__m128i alpha,__m128i coverage) {
    const auto zero=_mm_setzero_si128();
    const auto product=_mm_mullo_epi16(_mm_packs_epi32(alpha,zero),_mm_packs_epi32(coverage,zero));
    return _mm_unpacklo_epi16(round_bgra16_div255(product),zero);
}

inline __m128i scale_alpha_percent32(__m128i alpha,__m128i percent16) {
    const auto zero=_mm_setzero_si128();
    const auto product=_mm_add_epi16(_mm_mullo_epi16(_mm_packs_epi32(alpha,zero),percent16),_mm_set1_epi16(50));
    // 5243 / 2^19 gives exact truncating division by 100 over [0,25550].
    const auto rounded=_mm_srli_epi16(_mm_mulhi_epu16(product,_mm_set1_epi16(5243)),3);
    return _mm_unpacklo_epi16(rounded,zero);
}

// For the compositor's 24-bit numerators and divisors up to 65025, float
// rounding cannot cross an integer boundary of a non-integer quotient.
inline __m128i divide_u24(__m128i numerator,__m128i denominator) {
    return _mm_cvttps_epi32(_mm_div_ps(_mm_cvtepi32_ps(numerator),_mm_cvtepi32_ps(denominator)));
}

inline __m128i premultiply_bgra16(__m128i channels) {
    const auto alpha=_mm_or_si128(bgra16_alpha(channels),_mm_set_epi16(255,0,0,0,255,0,0,0));
    return round_bgra16_div255(_mm_mullo_epi16(channels,alpha));
}

inline void premultiply(const std::uint32_t* source, std::uint32_t* dest, int count) {
    // SSE2 is part of Windows x64. Preserve alpha while rounding RGB/255.
    const auto zero = _mm_setzero_si128();
    int i = 0;
    for (; i + 4 <= count; i += 4) {
        const auto input = _mm_loadu_si128(reinterpret_cast<const __m128i*>(source + i));
        auto output = input;
        if (_mm_movemask_ps(_mm_castsi128_ps(_mm_cmpeq_epi32(_mm_and_si128(input, _mm_set1_epi32(-16777216)),
                                                           _mm_set1_epi32(-16777216)))) != 15)
            output = _mm_packus_epi16(premultiply_bgra16(_mm_unpacklo_epi8(input, zero)),
                                      premultiply_bgra16(_mm_unpackhi_epi8(input, zero)));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(dest + i), output);
    }
    for (; i < count; ++i) {
        const auto p = source[i], alpha = p >> 24;
        std::uint32_t result = p & 0xff000000u;
        for (unsigned bit = 0; bit < 24; bit += 8)
            result |= ((((p >> bit) & 255) * alpha + 127) / 255) << bit;
        dest[i] = result;
    }
}

inline __m128i blend_bgra16_over_opaque(__m128i source,__m128i backdrop) {
    const auto alpha=bgra16_alpha(source);
    const auto remaining=_mm_sub_epi16(_mm_set1_epi16(255),alpha);
    return round_bgra16_div255(_mm_add_epi16(_mm_mullo_epi16(source,alpha),
                                             _mm_mullo_epi16(backdrop,remaining)));
}
}
