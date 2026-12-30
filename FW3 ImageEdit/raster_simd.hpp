#pragma once
#include <emmintrin.h>
#include <algorithm>
#include <bit>
#include <cstdint>

namespace edit {
inline bool uniform_pixels(const std::uint32_t* pixels,size_t count,std::uint32_t first) {
    const auto color=_mm_set1_epi32(static_cast<int>(first));
    size_t i=0;
    for(;i+4<=count;i+=4) {
        const auto batch=_mm_loadu_si128(reinterpret_cast<const __m128i*>(pixels+i));
        if(_mm_movemask_epi8(_mm_cmpeq_epi32(batch,color))!=0xffff) return false;
    }
    for(;i<count;++i) if(pixels[i]!=first) return false;
    return true;
}

inline __m128i premultiply_bgra16(__m128i channels);

template<bool Straight>
inline __m128i sum_pixel_pairs(__m128i p) {
    const auto zero=_mm_setzero_si128();
    auto lo=_mm_unpacklo_epi8(p,zero),hi=_mm_unpackhi_epi8(p,zero);
    if constexpr(Straight) {
        lo=premultiply_bgra16(lo);
        hi=premultiply_bgra16(hi);
    }
    return _mm_add_epi16(lo,hi);
}

// Four pixels per load. Callers bound the block to 256 pixels and the
// width to a multiple of four, so every channel total fits in 16 bits.
template<bool Straight=false>
inline __m128i sum_bgra_block(const std::uint32_t* src,int stride,int w,int h) {
    const auto zero=_mm_setzero_si128();
    auto sum=zero;
    for(int j=0;j<h;++j) for(int i=0;i<w;i+=4) {
        const auto p=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+j*stride+i));
        sum=_mm_add_epi16(sum,sum_pixel_pairs<Straight>(p));
    }
    return _mm_add_epi16(sum,_mm_srli_si128(sum,8));
}

// A complete block up to 16x16 including rounding fits in unsigned 16-bit lanes.
// For straight alpha, round each product before averaging, exactly as for upload.
template<bool Straight>
inline __m128i canvas_sum(const std::uint32_t* src,int stride,int side) {
    if(side==2) {
        const auto a=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(src));
        const auto b=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(src+stride));
        const auto sum=sum_pixel_pairs<Straight>(_mm_unpacklo_epi64(a,b));
        return _mm_add_epi16(sum,_mm_srli_si128(sum,8));
    }
    if constexpr(Straight) {
        if((*src>>24)==255) {
            const auto sum=sum_bgra_block(src,stride,side,side);
            if(_mm_extract_epi16(sum,3)==255*side*side) return sum;
        }
    }
    return sum_bgra_block<Straight>(src,stride,side,side);
}

template<bool Straight>
inline void reduce_canvas(const std::uint32_t* pixels,int stride,std::uint32_t* out,int width,int height,int side) {
    // Canvas reductions are powers of two from 2 to 64. A staged input may alias out.
    const auto zero=_mm_setzero_si128();
    const auto bias=_mm_set1_epi16(short(side*side/2));
    const auto shift=_mm_cvtsi32_si128(2*std::countr_zero(unsigned(side)));
    for(int y=0;y<height;y+=side) for(int x=0;x<width;x+=side) {
        const int h=std::min(height-y,side),w=std::min(width-x,side);
        const auto* src=pixels+y*stride+x;
        if constexpr(Straight) {
            // Two neighbouring 2x2 averages share a pair of 128-bit loads.
            if(side==2&&h==2&&x+4<=width) {
                const auto a=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src));
                const auto b=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src+stride));
                const auto even=_mm_unpacklo_epi64(a,b),odd=_mm_unpackhi_epi64(a,b);
                const auto alpha=_mm_set1_epi32(-16777216);
                const auto both=_mm_and_si128(_mm_and_si128(a,b),alpha);
                const bool opaque=_mm_movemask_epi8(_mm_cmpeq_epi32(both,alpha))==0xffff;
                const auto left=opaque?sum_pixel_pairs<false>(even):sum_pixel_pairs<true>(even);
                const auto right=opaque?sum_pixel_pairs<false>(odd):sum_pixel_pairs<true>(odd);
                const auto sum=_mm_add_epi16(_mm_unpacklo_epi64(left,right),_mm_unpackhi_epi64(left,right));
                const auto avg=_mm_srli_epi16(_mm_add_epi16(sum,bias),2);
                _mm_storel_epi64(reinterpret_cast<__m128i*>(out),_mm_packus_epi16(avg,zero));
                out+=2;
                x+=2;
                continue;
            }
        }
        if(side<=16&&w==side&&h==side) {
            const auto sum=canvas_sum<Straight>(src,stride,side);
            const auto avg=_mm_srl_epi16(_mm_add_epi16(sum,bias),shift);
            *out++=std::uint32_t(_mm_cvtsi128_si32(_mm_packus_epi16(avg,zero)));
            continue;
        }
        if(side>16&&w==side&&h==side) {
            auto total=_mm_set1_epi32(side*side/2);
            for(int j=0;j<side;j+=16) for(int i=0;i<side;i+=16) {
                const auto sum=canvas_sum<Straight>(src+j*stride+i, stride,16);
                total=_mm_add_epi32(total,_mm_unpacklo_epi16(sum,zero));
            }
            const auto avg=_mm_packs_epi32(_mm_srl_epi32(total,shift),zero);
            *out++=std::uint32_t(_mm_cvtsi128_si32(_mm_packus_epi16(avg,zero)));
            continue;
        }
        unsigned a=0,r=0,g=0,b=0;
        for(int j=0;j<h;++j) for(int i=0;i<w;++i) {
            const auto p=src[j*stride+i];
            const auto channel=[&](unsigned c){
                if constexpr(Straight) return (c*(p>>24)+127)/255;
                else return c;
            };
            a+=p>>24;r+=channel((p>>16)&255);g+=channel((p>>8)&255);b+=channel(p&255);
        }
        const unsigned n=w*h;
        const auto avg=[&](unsigned c){return (c+n/2)/n;};
        *out++=(avg(a)<<24)|(avg(r)<<16)|(avg(g)<<8)|avg(b);
    }
}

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

// Four independent straight-alpha source-over blends for a single pigment.
// Match stroke_pixel's separate rounding of weight, pigment alpha and RGB.
inline __m128i soft_over_four(__m128i original,std::uint32_t color,unsigned strength,unsigned samples) {
    const auto zero=_mm_setzero_si128(),max=_mm_set1_epi16(255);
    const auto coverage=_mm_unpacklo_epi8(_mm_cvtsi32_si128(int(samples)),zero);
    const auto product=_mm_mullo_epi16(coverage,_mm_set1_epi16(short(strength)));
    // Exact /255 for a 16-bit dividend, including full strength (256).
    const auto biased=_mm_add_epi16(product,_mm_set1_epi16(127));
    const auto weight=_mm_srli_epi16(_mm_mulhi_epu16(biased,_mm_set1_epi16(short(-32639))),7);
    const auto pigment=_mm_mullo_epi16(weight,_mm_set1_epi16(short(color>>24)));
    const auto alpha=_mm_srli_epi16(_mm_add_epi16(pigment,_mm_set1_epi16(128)),8);
    const auto base=_mm_packs_epi32(_mm_srli_epi32(original,24),zero);
    const auto front=_mm_mullo_epi16(alpha,max);
    const auto back=_mm_mullo_epi16(base,_mm_sub_epi16(max,alpha));
    const auto total=_mm_add_epi16(front,back);
    const auto empty=_mm_cmpeq_epi16(total,zero);
    // Preserve hidden RGB if both alphas vanish by giving the original unit weight.
    const auto f=_mm_cvtepi32_ps(_mm_unpacklo_epi16(front,zero));
    const auto b=_mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_sub_epi16(back,empty),zero));
    const auto denominator=_mm_add_ps(f,b);
    const auto rounding=_mm_cvtepi32_ps(_mm_unpacklo_epi16(_mm_srli_epi16(total,1),zero));
    // Products and sums are exact below 2^24. Same quotient bound as divide_u24.
    const auto channel=[&](int shift) {
        const auto src=_mm_set1_ps(float((color>>shift)&255));
        const auto dst=_mm_cvtepi32_ps(_mm_and_si128(_mm_srli_epi32(original,shift),_mm_set1_epi32(255)));
        const auto sum=_mm_add_ps(_mm_mul_ps(src,f),_mm_mul_ps(dst,b));
        return _mm_slli_epi32(_mm_cvttps_epi32(_mm_div_ps(_mm_add_ps(sum,rounding),denominator)),shift);
    };
    const auto a=_mm_slli_epi32(_mm_unpacklo_epi16(round_bgra16_div255(total),zero),24);
    return _mm_or_si128(_mm_or_si128(a,channel(16)),_mm_or_si128(channel(8),channel(0)));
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
