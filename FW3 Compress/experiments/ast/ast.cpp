#include "ast.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <cstdlib>
#if (defined(__SSE2__) || defined(_M_X64)) && !defined(FW3_AST_SCALAR)
#include <emmintrin.h>
#define FW3_AST_SSE2 1
#endif

namespace fw3::ast {
namespace {
using U = std::uint64_t;
using Size = std::size_t;
template<unsigned W>
inline U read(const Byte* p) noexcept {
    if constexpr (std::endian::native == std::endian::little) {
        U v = 0;
        std::memcpy(&v,p,W);
        return v;
    }
    U v = 0;
    for (unsigned k = 0; k < W; ++k) v |= U(p[k]) << (8*k);
    return v;
}

template<Size N>
bool starts(Bytes b, const char (&magic)[N]) noexcept {
    return b.size() >= N-1 && std::memcmp(b.data(),magic,N-1) == 0;
}

// A high bit in the first matching byte identifies E8 or E9. Borrow can
// mark later bytes too, so only consume the first hit before scanning again.
inline unsigned branchOffset(const Byte* p) noexcept {
    U x = (read<8>(p) & 0xfefefefefefefefeULL) ^ 0xe8e8e8e8e8e8e8e8ULL;
    return std::countr_zero((x-0x0101010101010101ULL) & ~x & 0x8080808080808080ULL)/8;
}

bool hasBranches(Bytes b, unsigned& examined) noexcept {
    const Size width = std::min<Size>(b.size()/4,512);
    const Size last = b.size()-width;
    const unsigned threshold = std::max(2u,unsigned(width/80));
    unsigned hits = 0;
    for (Size offset : {Size(0),last/3,last-last/3,last}) {
        auto p = b.data()+offset;
        examined += unsigned(width);
        for (Size i=0; i+12 <= width;) {
            unsigned next = branchOffset(p+i);
            i += next;
            if (next == 8) continue;
            if (Byte(p[i+4]+1) <= 1 && ++hits >= threshold) return true;
            i += 5;
        }
    }
    return false;
}

// Read scalar and uniform RGB tags in the first classic TIFF directory.
// Missing, truncated or unsupported directories are left untouched.
Format tiffFormat(Bytes b, bool big) noexcept {
    auto field=[&](Size pos, unsigned width) {
        std::uint32_t x=0;
        for (unsigned i=0;i<width;++i)
            x=(x<<8)|b[pos+(big ? i : width-1-i)];
        return x;
    };
    if (b.size()<8) return Format::tiff;
    Size pos=field(4,4);
    if (pos<8 || pos>b.size()-2) return Format::tiff;
    const auto count=field(pos,2);
    pos+=2;
    if (count>128 || count>(b.size()-pos)/12) return Format::tiff;
    unsigned depth=0, compression=1, samples=1, type=1, predictor=1, layout=1;
    for (unsigned i=0; i<count; ++i,pos+=12) {
        unsigned tag=field(pos,2);
        if (tag!=258 && tag!=259 && tag!=277 && tag!=284 && tag!=317 && tag!=339) continue;
        if (field(pos+2,2)!=3) return Format::tiff;
        const auto values=field(pos+4,4);
        unsigned value=field(pos+8,2);
        if (values==3 && (tag==258 || tag==339)) {
            Size at=field(pos+8,4);
            if (at>b.size()-6) return Format::tiff;
            value=field(at,2);
            if (field(at+2,2)!=value || field(at+4,2)!=value) return Format::tiff;
        } else if (values!=1) return Format::tiff;
        switch (tag) {
        case 258: depth=value; break;
        case 259: compression=value; break;
        case 277: samples=value; break;
        case 284: layout=value; break;
        case 317: predictor=value; break;
        case 339: type=value; break;
        }
    }
    if (compression!=1 || type<1 || type>2 || predictor!=1) return Format::tiff;
    if (depth==8 && samples==3 && (layout==1 || layout==2))
        return layout==2 ? Format::planar8 : Format::rgb8;
    if (depth==16 && samples==1)
        return big ? Format::gray16be : Format::gray16;
    return Format::tiff;
}

#ifdef FW3_AST_SSE2
inline __m128i load16(const Byte* p) noexcept {
    return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p));
}
inline unsigned printableMask(__m128i v) noexcept {
    auto range = _mm_and_si128(_mm_cmpgt_epi8(v,_mm_set1_epi8(31)),_mm_cmpgt_epi8(_mm_set1_epi8(127),v));
    auto eq = [&](char c){return _mm_cmpeq_epi8(v,_mm_set1_epi8(c));};
    return _mm_movemask_epi8(_mm_or_si128(range,_mm_or_si128(eq(13),_mm_or_si128(eq(9),eq(10)))));
}
#endif

struct Stats {
    unsigned n{}, ascii{}, zeros{}, even{}, odd{}, repeats{}, utf8Bytes{};
    unsigned highZero{}, close[5]{}, steps[4]{}, equal[4]{};
    std::array<unsigned,32> hashes{};

    void add(Bytes s) noexcept {
        const unsigned priorAscii = ascii, priorZeros = zeros;
        // Windows begin at multiples of eight. No differences across gaps.
        unsigned pos=0;
#ifdef FW3_AST_SSE2
        for (;pos+16<=s.size();pos+=16) {
            auto v=load16(s.data()+pos);
            unsigned mask=_mm_movemask_epi8(_mm_cmpeq_epi8(v,_mm_setzero_si128()));
            zeros+=std::popcount(mask);
            odd+=std::popcount(mask&0xaaaa);
            ascii+=std::popcount(printableMask(v));
        }
#endif
        for (unsigned i = pos; i < s.size(); ++i) {
            unsigned x = s[i];
            ascii += (x-32 < 95) | (x-9 < 2) | (x == 13);
            zeros += x == 0;
            odd += (i & 1) & (x == 0);
        }
        const unsigned printable = ascii-priorAscii;
        if (zeros == priorZeros && printable*100 < s.size()*94 && (printable*5 >= s.size()*3 ||
            (s[0] & s[1] & s[2] & s[3] & 128) != 0 || printable*4 < s.size())) {
            // Count complete multibyte sequences. Window edges can split a
            // code point. This is a text hint, not a Unicode validator.
            for (Size i=0; i<s.size();) {
                const unsigned c = s[i++];
                if (c<194 || c>244) continue;
                const unsigned more = 1+(c>=224)+(c>=240);
                if (more > s.size()-i) break;
                unsigned k = 0;
                while (k<more && (s[i+k]&192)==128) ++k;
                if (k==more) utf8Bytes += more+1;
                i += k;
            }
        }
        even = zeros - odd;
        n += unsigned(s.size());
        pos=8;
#ifdef FW3_AST_SSE2
        for (;pos+16<=s.size();pos+=16) {
            const auto p=s.data()+pos;
            auto near=[&](unsigned d) {
                auto diff=_mm_add_epi8(_mm_sub_epi8(load16(p),load16(p-d)),_mm_set1_epi8(3));
                auto mask=_mm_cmpeq_epi8(_mm_subs_epu8(diff,_mm_set1_epi8(6)),_mm_setzero_si128());
                // Same staggered samples as scalar positions 0,3,4,7,...
                return 2*std::popcount(unsigned(_mm_movemask_epi8(mask))&0x9999);
            };
            close[1]+=near(1);
            close[3]+=near(3);
            close[4]+=near(4);
        }
#endif
        for (unsigned i = pos; i < s.size(); i+=2) {
            const auto j = i+((i/2)&1);
            if (j >= s.size()) break;
            auto near = [&](unsigned d) { return Byte(s[j]-s[j-d]+3) <= 6; };
            close[1] += 2*near(1);
            close[3] += 2*near(3);
            close[4] += 2*near(4);
        }
        for (unsigned i = 8; i+8 <= s.size(); i += 8) {
            const Byte* p = s.data()+i;
            const U x = read<8>(p);
            highZero += (x >> 16 & 65535) == 0 && (x >> 48) == 0;
            const auto h = unsigned((x * 0x9e3779b97f4a7c15ULL) >> 54);
            auto& slot = hashes[h >> 5];
            const unsigned bit = 1u << (h & 31);
            repeats += (slot & bit) != 0;
            slot |= bit;
            // Count nonconstant small signed increments on aligned lanes.
            auto step = [&]<unsigned W>(unsigned j) {
                constexpr U mask = ~U(0) >> (64-W*8);
                const U d = (x - read<W>(p-W)) & mask;
                steps[j] += ((d + 127) & mask) < 255 && d != 0;
                equal[j] += d == 0;
            };
            step.template operator()<2>(1);
            step.template operator()<4>(2);
            step.template operator()<8>(3);
        }
    }
};

#ifdef FW3_AST_SSE2
// Encoding needs the last sample in lane zero. Decoding adds it to
// every lane after the inclusive prefix sum. Both expose it in lane zero.
template<bool Restore>
inline __m128i predict16(__m128i v,__m128i& carry) noexcept {
    if constexpr (Restore) {
        v=_mm_add_epi16(v,_mm_slli_si128(v,2));
        v=_mm_add_epi16(v,_mm_slli_si128(v,4));
        v=_mm_add_epi16(v,_mm_slli_si128(v,8));
        v=_mm_add_epi16(v,carry);
        carry=_mm_shuffle_epi32(_mm_shufflehi_epi16(v,255),255);
        return v;
    } else {
        auto d=_mm_sub_epi16(v,_mm_or_si128(_mm_slli_si128(v,2),carry));
        carry=_mm_srli_si128(v,14);
        return d;
    }
}
#endif

template<unsigned W, bool Delta, bool Restore, bool BigEndian=false>
void lanes(Bytes src, Output dst) noexcept {
    const Size count = src.size()/W;
    U prev = 0;
    Size i = 0;
#ifdef FW3_AST_SSE2
    if constexpr (W == 1 && Delta) {
        auto carry=_mm_setzero_si128();
        for (; i+16<=count; i+=16) {
            auto v=_mm_loadu_si128(reinterpret_cast<const __m128i*>(src.data()+i));
            if constexpr (Restore) {
                v=_mm_add_epi8(v,_mm_slli_si128(v,1));
                v=_mm_add_epi8(v,_mm_slli_si128(v,2));
                v=_mm_add_epi8(v,_mm_slli_si128(v,4));
                v=_mm_add_epi8(v,_mm_slli_si128(v,8));
                v=_mm_add_epi8(v,carry);
                carry=_mm_shufflehi_epi16(_mm_unpackhi_epi8(v,v),255);
                carry=_mm_shuffle_epi32(carry,255);
            } else {
                auto d=_mm_sub_epi8(v,_mm_or_si128(_mm_slli_si128(v,1),carry));
                carry=_mm_srli_si128(v,15);
                v=d;
            }
            _mm_storeu_si128(reinterpret_cast<__m128i*>(dst.data()+i),v);
        }
        prev=Byte(_mm_cvtsi128_si32(carry));
    }
    if constexpr (W == 2) {
        auto carry=_mm_setzero_si128();
        auto transform=[&](__m128i v) {
            if constexpr (Delta && Restore) v=predict16<true>(v,carry);
            if constexpr (BigEndian) v=_mm_or_si128(_mm_slli_epi16(v,8),_mm_srli_epi16(v,8));
            if constexpr (Delta && !Restore) v=predict16<false>(v,carry);
            return v;
        };
        for (; i+16<=count; i+=16) {
            auto load=[](const Byte* p) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p)); };
            auto save=[](Byte* p,__m128i v) { _mm_storeu_si128(reinterpret_cast<__m128i*>(p),v); };
            if constexpr (Restore) {
                auto a=load(src.data()+i), b=load(src.data()+count+i);
                save(dst.data()+2*i,transform(_mm_unpacklo_epi8(a,b)));
                save(dst.data()+2*i+16,transform(_mm_unpackhi_epi8(a,b)));
            } else {
                auto a=transform(load(src.data()+2*i));
                auto b=transform(load(src.data()+2*i+16));
                auto mask=_mm_set1_epi16(255);
                save(dst.data()+i,_mm_packus_epi16(_mm_and_si128(a,mask),_mm_and_si128(b,mask)));
                save(dst.data()+count+i,_mm_packus_epi16(_mm_srli_epi16(a,8),_mm_srli_epi16(b,8)));
            }
        }
        if constexpr (Delta) prev=std::uint16_t(_mm_cvtsi128_si32(carry));
    }
    if constexpr (W == 4) {
        // Transpose sixteen little-endian words per group. The predictor
        // carries the final original word across group and scalar boundaries.
        auto load=[](const Byte* p) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p)); };
        auto save=[](Byte* p,__m128i v) { _mm_storeu_si128(reinterpret_cast<__m128i*>(p),v); };
        __m128i carry = _mm_setzero_si128();
        for (; i+16<=count; i+=16) {
            if constexpr (!Restore) {
                auto next = [&](const Byte* p) {
                    auto x=load(p);
                    if constexpr (!Delta) return x;
                    auto d=_mm_sub_epi32(x,_mm_or_si128(_mm_slli_si128(x,4),carry));
                    carry=_mm_srli_si128(x,12);
                    return d;
                };
                const auto p=src.data()+i*4;
                auto a=next(p);
                auto b=next(p+16);
                auto c=next(p+32);
                auto d=next(p+48);
                auto plane = [&]<int bits>(Byte* dest) {
                    auto get = [](__m128i v) { return _mm_and_si128(_mm_srli_epi32(v,bits),_mm_set1_epi32(255)); };
                    auto lo=_mm_packs_epi32(get(a),get(b));
                    auto hi=_mm_packs_epi32(get(c),get(d));
                    save(dest,_mm_packus_epi16(lo,hi));
                };
                auto out=dst.data()+i;
                plane.template operator()<0>(out);
                plane.template operator()<8>(out+count);
                plane.template operator()<16>(out+2*count);
                plane.template operator()<24>(out+3*count);
            } else {
                auto p=src.data()+i;
                auto a=load(p), b=load(p+count), c=load(p+2*count), d=load(p+3*count);
                auto l=_mm_unpacklo_epi8(a,b), h=_mm_unpackhi_epi8(a,b);
                auto m=_mm_unpacklo_epi8(c,d), n=_mm_unpackhi_epi8(c,d);
                auto put = [&](Byte* out,__m128i v) {
                    if constexpr (Delta) {
                        v=_mm_add_epi32(v,_mm_slli_si128(v,4));
                        v=_mm_add_epi32(v,_mm_slli_si128(v,8));
                        v=_mm_add_epi32(v,carry);
                        carry=_mm_shuffle_epi32(v,255);
                    }
                    save(out,v);
                };
                auto out=dst.data()+4*i;
                put(out,_mm_unpacklo_epi16(l,m));
                put(out+16,_mm_unpackhi_epi16(l,m));
                put(out+32,_mm_unpacklo_epi16(h,n));
                put(out+48,_mm_unpackhi_epi16(h,n));
            }
        }
        if constexpr (Delta) prev=std::uint32_t(_mm_cvtsi128_si32(carry));
    }
#endif
    for (; i < count; ++i) {
        if constexpr (Restore) {
            U x = 0;
            for (unsigned k = 0; k < W; ++k) x |= U(src[k*count+i]) << (8*k);
            if constexpr (Delta) x += prev;
            for (unsigned k = 0; k < W; ++k) dst[i*W+(BigEndian ? W-1-k : k)] = Byte(x >> (8*k));
            prev = x;
        } else {
            U x = 0;
            for (unsigned k=0; k<W; ++k) x |= U(src[i*W+(BigEndian ? W-1-k : k)]) << (8*k);
            const U y = Delta ? x-prev : x;
            for (unsigned k = 0; k < W; ++k) dst[k*count+i] = Byte(y >> (8*k));
            prev = x;
        }
    }
    for (Size i = count*W; i < src.size(); ++i) dst[i] = src[i];
}

template<unsigned W, bool Restore>
void channels(Bytes src, Output dst) noexcept {
    const Size count = src.size()/W;
    for (unsigned c = 0; c < W; ++c) {
        Byte prev = 0;
        for (Size i = 0; i < count; ++i) {
            if constexpr (Restore) {
                prev = Byte(prev + src[c*count+i]);
                dst[i*W+c] = prev;
            } else {
                const Byte x = src[i*W+c];
                dst[c*count+i] = Byte(x-prev);
                prev = x;
            }
        }
    }
    for (Size i = count*W; i < src.size(); ++i) dst[i] = src[i];
}

// Two unsigned modulo-16-bit predictors: left and (right - left).
// Keeping their byte planes separate gives quiet channels long runs.
template<bool Restore>
void stereo(Bytes src, Output dst) noexcept {
    const Size count = src.size()/4;
    unsigned left = 0, side = 0;
    Size i=0;
#ifdef FW3_AST_SSE2
    auto lc=_mm_setzero_si128(), sc=_mm_setzero_si128();
    for (; i+8<=count; i+=8) {
        if constexpr (Restore) {
            auto plane=[&](Size k) {
                return _mm_loadl_epi64(reinterpret_cast<const __m128i*>(src.data()+k*count+i));
            };
            auto l=predict16<true>(_mm_unpacklo_epi8(plane(0),plane(1)),lc);
            auto s=predict16<true>(_mm_unpacklo_epi8(plane(2),plane(3)),sc);
            auto r=_mm_add_epi16(l,s);
            auto p=reinterpret_cast<__m128i*>(dst.data()+4*i);
            _mm_storeu_si128(p,_mm_unpacklo_epi16(l,r));
            _mm_storeu_si128(p+1,_mm_unpackhi_epi16(l,r));
        } else {
            auto p=reinterpret_cast<const __m128i*>(src.data()+4*i);
            auto a=_mm_loadu_si128(p), b=_mm_loadu_si128(p+1);
            // Sign-extend before signed packing so every 16-bit pattern survives.
            auto low=[](__m128i v){return _mm_srai_epi32(_mm_slli_epi32(v,16),16);};
            auto l=_mm_packs_epi32(low(a),low(b));
            auto r=_mm_packs_epi32(_mm_srai_epi32(a,16),_mm_srai_epi32(b,16));
            auto store=[&](Size k,__m128i d) {
                auto lo=_mm_and_si128(d,_mm_set1_epi16(255));
                auto bytes=_mm_packus_epi16(lo,_mm_srli_epi16(d,8));
                auto out=dst.data()+k*count+i;
                _mm_storel_epi64(reinterpret_cast<__m128i*>(out),bytes);
                _mm_storel_epi64(reinterpret_cast<__m128i*>(out+count),_mm_srli_si128(bytes,8));
            };
            store(0,predict16<false>(l,lc));
            store(2,predict16<false>(_mm_sub_epi16(r,l),sc));
        }
    }
    left=std::uint16_t(_mm_cvtsi128_si32(lc));
    side=std::uint16_t(_mm_cvtsi128_si32(sc));
#endif
    for (; i<count; ++i) {
        if constexpr (Restore) {
            left += src[i] | (unsigned(src[count+i])<<8);
            side += src[2*count+i] | (unsigned(src[3*count+i])<<8);
            const unsigned right = left+side;
            dst[4*i] = Byte(left);
            dst[4*i+1] = Byte(left>>8);
            dst[4*i+2] = Byte(right);
            dst[4*i+3] = Byte(right>>8);
        } else {
            const unsigned l = unsigned(read<2>(&src[4*i]));
            const unsigned s = unsigned(read<2>(&src[4*i+2]))-l;
            dst[i] = Byte(l-left);
            dst[count+i] = Byte((l-left)>>8);
            dst[2*count+i] = Byte(s-side);
            dst[3*count+i] = Byte((s-side)>>8);
            left = l;
            side = s;
        }
    }
    for (Size i=count*4; i<src.size(); ++i) dst[i]=src[i];
}

template<bool Restore>
inline void relocate(Bytes src, Output dst, Size i) noexcept {
    if (Byte(src[i+3]+1) > 1) return;
    auto x = std::uint32_t(read<4>(src.data()+i));
    const auto pos = std::uint32_t(i+4);
    x = Restore ? x-pos : x+pos;
    x = (x & 0xffffffu) | ((0u-((x>>24)&1))<<24);
    if constexpr (std::endian::native == std::endian::little)
        std::memcpy(dst.data()+i,&x,4);
    else for (unsigned k=0;k<4;++k) dst[i+k]=Byte(x>>(8*k));
}

template<bool Restore>
bool transform(Filter f, Bytes src, Output dst) noexcept {
    if (src.size() != dst.size()) return false;
    switch (f) {
    case Filter::none: std::copy(src.begin(),src.end(),dst.begin()); break;
    case Filter::split2: lanes<2,false,Restore>(src,dst); break;
    case Filter::split4: lanes<4,false,Restore>(src,dst); break;
    case Filter::delta1: lanes<1,true,Restore>(src,dst); break;
    case Filter::delta2: lanes<2,true,Restore>(src,dst); break;
    case Filter::delta2be: lanes<2,true,Restore,true>(src,dst); break;
    case Filter::delta4: lanes<4,true,Restore>(src,dst); break;
    case Filter::delta8: lanes<8,true,Restore>(src,dst); break;
    case Filter::rgb: channels<3,Restore>(src,dst); break;
    case Filter::rgba: channels<4,Restore>(src,dst); break;
    case Filter::stereo: stereo<Restore>(src,dst); break;
    case Filter::branch: {
        // E8/E9 with sign-extended 25-bit operands. Preserve the predicate
        // under modular addition so both directions skip exactly four bytes.
        // Each relocation only changes the four bytes skipped by the scan.
        if(src.data()!=dst.data())std::copy(src.begin(),src.end(),dst.begin());
        Size i=0;
#ifdef FW3_AST_SSE2
        const auto mask = _mm_set1_epi8(-2);
        const auto opcode = _mm_set1_epi8(-24);
        while (src.size()-i >= 36) {
            const auto candidates = [&](Size pos) {
                auto v = _mm_loadu_si128(reinterpret_cast<const __m128i*>(src.data()+pos));
                return unsigned(_mm_movemask_epi8(_mm_cmpeq_epi8(_mm_and_si128(v,mask),opcode)));
            };
            unsigned hit = candidates(i) | (candidates(i+16)<<16);
            const Size base=i;
            i+=32;
            while (hit) {
                const auto k = std::countr_zero(hit);
                relocate<Restore>(src,dst,base+k+1);
                // Skip operands even when they are not sign-extended. A
                // nested opcode must not alter the decoder's skip count.
                if (k>=27) { i=base+k+5; break; }
                hit &= ~0u << (k+5);
            }
        }
#endif
        while (src.size()-i >= 5) {
            if (src.size()-i >= 12) {
                const unsigned next = branchOffset(src.data()+i);
                i+=next;
                if (next==8) continue;
            } else if ((src[i]&0xfe)!=0xe8) { ++i; continue; }
            relocate<Restore>(src,dst,i+1);
            i+=5;
        }
        break;
    }
    default: return false;
    }
    return true;
}
} // namespace

Format identify(Bytes b) noexcept {
    if (starts(b,"PK\x03\x04") || starts(b,"PK\x05\x06")) return Format::zip;
    if (starts(b,"\x89PNG\r\n\x1a\n")) return Format::png;
    if (starts(b,"\xff\xd8\xff")) return Format::jpeg;
    if (starts(b,"\x1f\x8b\x08")) return Format::gzip;
    if (starts(b,"\x28\xb5\x2f\xfd")) return Format::zstd;
    if (starts(b,"%PDF-")) return Format::pdf;
    if (starts(b,"MZ") && b.size() >= 64) {
        const auto pos = read<4>(b.data()+60);
        if (pos <= b.size()-4 && starts(b.subspan(Size(pos)),"PE\0\0")) {
            return Format::pe;
        }
    }
    if (starts(b,"\x7f" "ELF")) return Format::elf;
    if (starts(b,"\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1")) return Format::compound;
    if (starts(b,"II*\0")) return tiffFormat(b,false);
    if (starts(b,"MM\0*")) return tiffFormat(b,true);
    if (b.size()>=16 && b[2]==0xda && b[3]==0x27 && starts(b.subspan(12),"CmnD"))
        return Format::icu;
    if (starts(b,"GIF87a") || starts(b,"GIF89a")) return Format::gif;
    if (starts(b,"8BPS")) return Format::psd;
    if (starts(b,"\x01\xda") && b.size()>=512 && b[2]<=1 && (b[3]==1 || b[3]==2))
        return Format::sgi;
    if (starts(b,"\0\0\x01\0") && b.size()>=22 && read<2>(&b[4])>0 && read<4>(&b[18])>=22) {
        if (read<2>(&b[4])==1 && read<2>(&b[12])==24 && read<4>(&b[18])<=b.size()-4 &&
            read<4>(&b[Size(read<4>(&b[18]))])==40) return Format::bitmap24;
        return Format::icon;
    }
    if (starts(b,"BM")) {
        if (b.size()>=54 && read<4>(&b[14])>=40 && read<2>(&b[28])==8 &&
            (read<4>(&b[30])<=1) && read<4>(&b[10])>=1024) return Format::palette8;
        if (b.size()>=54 && read<4>(&b[14])>=40 && read<2>(&b[28])==32 &&
            (read<4>(&b[30])==0 || read<4>(&b[30])==3)) return Format::bitmap32;
        if (b.size()>=54 && read<4>(&b[14])>=40 && read<2>(&b[28])==24 &&
            read<4>(&b[30])==0) return Format::bitmap24;
        return Format::bmp;
    }
    if (starts(b,"RIFF") && b.size()>=12) {
        if (starts(b.subspan(8),"WEBP")) return Format::webp;
        if (starts(b.subspan(8),"WAVE")) {
            // Limit header work even for streams with many tiny chunks.
            for (Size pos=12; pos<=4096 && b.size()-pos>=8;) {
                const auto len = read<4>(&b[pos+4]);
                if (len>b.size()-pos-8) break;
                if (starts(b.subspan(pos),"fmt ") && len>=16) {
                    auto p=b.data()+pos+8;
                    const auto channels=read<2>(p+2);
                    if (read<2>(p)==1 && read<2>(p+14)==16 && read<2>(p+12)==channels*2) {
                        if (channels==2) return Format::stereo16;
                        if (channels==1) return Format::pcm16;
                    }
                    break;
                }
                if (len>4096 || len+(len&1)>b.size()-pos-8) break;
                pos+=Size(8+len+(len&1));
            }
            return Format::wave;
        }
    }
    if (starts(b,"SQLite format 3\0")) return Format::sqlite;
    if (starts(b,"\xff\xfe") || starts(b,"\xfe\xff")) return Format::utf16;
    return Format::unknown;
}

namespace {
struct FirstWindow {
    Stats stats;
    unsigned nonprint=UINT32_MAX;
};
template<bool reuse>
Plan classify(Bytes b, Format hint,FirstWindow* first) noexcept {
    unsigned sampled = 0, extra = 0;
    auto plan = [&](Kind k, Filter f = Filter::none) { return Plan{hint,k,f,sampled+extra}; };
    if (b.size() < 128) return plan(Kind::tiny);
    switch (hint) {
    case Format::jpeg: case Format::zip: case Format::png: case Format::gzip:
    case Format::zstd: case Format::gif: case Format::webp: case Format::icon:
    case Format::pdf: case Format::psd: case Format::tiff:
        return plan(Kind::mixed);
    case Format::stereo16: {
        // Prefer side prediction only for strongly correlated channels.
        unsigned side=0, magnitude=0;
        const Size count=std::min<Size>(b.size()/4,64);
        auto p=b.data()+((b.size()/2-count*2)&~Size(3));
        for (unsigned i=0;i<count;++i,p+=4) {
            const int l=std::int16_t(read<2>(p)), r=std::int16_t(read<2>(p+2));
            magnitude+=unsigned(std::abs(l)+std::abs(r));
            side+=unsigned(std::abs(l-r));
        }
        extra=unsigned(count*4);
        return plan(Kind::audio,side*6<magnitude ? Filter::stereo : Filter::delta4);
    }
    case Format::pcm16: return plan(Kind::audio, Filter::delta2);
    case Format::rgb8: case Format::planar8: {
        if (b.size()<16384) return plan(Kind::binary);
        unsigned adjacent=0, channel=0;
        for (Size j=1;j<=4;++j) {
            auto p=b.data()+(b.size()-64)/5*j;
            for (unsigned i=3;i<64;++i) {
                adjacent+=Byte(p[i]-p[i-1]+3)<=6;
                channel+=Byte(p[i]-p[i-3]+3)<=6;
            }
        }
        extra=256;
        if (hint==Format::planar8 && adjacent>128) return plan(Kind::pixels,Filter::delta1);
        if (hint==Format::rgb8 && channel>72 && channel>adjacent+24)
            return plan(Kind::pixels,Filter::rgb);
        return plan(Kind::pixels);
    }
    case Format::gray16be: case Format::gray16: {
        if (b.size()<16384) return plan(Kind::binary);
        // Do not fragment blank scanlines or constant masks.
        unsigned changes=0, zeros=0;
        for (Size j=1; j<=3; ++j) {
            auto p=b.data()+((b.size()-32)/4*j);
            for (unsigned k=2;k<32;++k) {
                changes+=p[k]!=p[k-2];
                zeros+=p[k]==0;
            }
        }
        extra=96;
        if (changes<18 || zeros>54) return plan(Kind::repetitive);
        return plan(Kind::pixels,hint==Format::gray16 ? Filter::delta2 : Filter::delta2be);
    }
    case Format::bitmap32: case Format::bitmap24: {
        if (b.size()<8192) return plan(Kind::binary);
        const unsigned stride=hint==Format::bitmap32 ? 4 : 3;
        unsigned changes=0, zeros=0;
        for (Size j=1;j<=8;++j) {
            auto p=b.data()+(b.size()-128)/9*j;
            for (unsigned i=stride;i<128;++i) {
                changes+=p[i]!=p[i-stride];
                zeros+=p[i]==0;
            }
        }
        extra=1024;
        // Flat masks already compress well as runs. Do not multiply the
        // number of runs by splitting the channels of sparse bitmaps.
        if (changes<128 || zeros>400) return plan(Kind::repetitive);
        return plan(Kind::pixels,stride==4 ? Filter::rgba : Filter::rgb);
    }
    case Format::palette8:
        if (starts(b,"BM") && b.size()>=54 && read<4>(&b[10])*10>b.size())
            return plan(Kind::pixels, Filter::split4);
        break;
    case Format::sgi:
        if (starts(b,"\x01\xda") && b.size()>=1024) {
            // RLE scanline tables store big-endian 32-bit offsets and sizes.
            const auto table = b[2]==1 ? 8ULL*(256u*b[8]+b[9])*(256u*b[10]+b[11]) : 0;
            if (table>b.size()-512) return plan(Kind::binary);
            if (table*4>b.size()) return plan(Kind::pixels,Filter::rgba);
            return plan(Kind::pixels,b[3]==2 ? Filter::delta2 : Filter::delta1);
        }
        return plan(Kind::binary);
    default: break;
    }
    const bool executable = hint == Format::pe || hint == Format::elf;
    // Compound documents can embed native executables. Require actual
    // branch evidence before using a relocation transform.
    if ((executable || hint == Format::compound) && hasBranches(b,extra)) return {hint,Kind::code,Filter::branch,extra};
    constexpr Size window = 64;
    // Check printable text before collecting the more expensive statistics.
    if (!executable && b.size() >= 4*window) {
        const Size last = b.size()-window;
        unsigned other = 0, textWindows = 0;
        for (Size offset : {Size(0),last/3,last-last/3,last}) {
            auto p = b.data()+(offset & ~Size(7));
            unsigned nonprint = 0;
            if constexpr(reuse) {
                if(!offset && first->nonprint!=UINT32_MAX) {
                    other+=first->nonprint;
                    textWindows+=first->nonprint<=1;
                    if(other>2 && !textWindows)break;
                    continue;
                }
            }
#ifdef FW3_AST_SSE2
            for (unsigned i=0;i<window;i+=16)
                nonprint+=std::popcount(~printableMask(load16(p+i))&0x8421u);
#else
            for (unsigned i=0; i<window; i+=4) {
                unsigned x = p[i+((i/4)&3)];
                nonprint += (x-32 >= 95) & (x-9 >= 2) & (x != 13);
            }
#endif
            if constexpr(reuse)if(!offset)first->nonprint=nonprint;
            other += nonprint;
            textWindows += nonprint <= 1;
            if (other > 2 && textWindows == 0) break;
        }
        if (other <= 2) return {hint,Kind::text,Filter::none,64+extra};
        // Two separated printable windows plus a binary region do not
        // support a uniform stride predictor over the entire block.
        if (textWindows >= 2 && other >= 5) return {hint,Kind::mixed,Filter::none,64+extra};
    }
    Stats s;
    if (b.size() <= 4*window) s.add(b);
    else {
        const Size last = b.size()-window;
        if constexpr(reuse) {
            if(!first->stats.n)first->stats.add(b.first(window));
            s=first->stats;
        } else s.add(b.first(window));
        for (Size offset : {last/3, last-last/3, last})s.add(b.subspan(offset & ~Size(7),window));
    }
    sampled=s.n;
    const unsigned n = s.n, words = n/8;
    if (s.zeros*10 > n*9) return plan(Kind::repetitive);
    if ((s.ascii+s.utf8Bytes)*100 >= n*94) return plan(Kind::text);
    if ((s.odd > n/3 || s.even > n/3) && s.ascii*3 > n && s.zeros*10 < n*6)
        return plan(Kind::wide_text,Filter::split2);
    if (s.repeats*10 > words*8) return plan(Kind::repetitive);
    if (hint==Format::bmp && s.zeros*2>n) return plan(Kind::binary);
    for (unsigned j : {3u,2u,1u}) {
        if (s.steps[j]*2 > words && (s.steps[j]+s.equal[j])*5 > words*4)
            return plan(Kind::numeric,j == 3 ? Filter::delta8 : j == 2 ? Filter::delta4 : Filter::delta2);
    }
    if (s.highZero*10 > words*7 && s.zeros*10 < n*7) return plan(Kind::numeric,Filter::split4);
    if (std::max(s.odd,s.even)*10 > n*4 && std::min(s.odd,s.even)*10 < n)
        return plan(Kind::numeric,Filter::split2);
    // Tables in executable data sections can resemble correlated pixels.
    // Require a separate image block before using a channel filter there.
    if (executable || hint==Format::icu) {
        // Embedded tables often have one nearly constant byte plane.
        if (b.size() >= 65536 && s.zeros*2 < n) {
            unsigned distinct[4]{}, nulls[2]{};
            std::uint32_t seen[4][8]{};
            const auto span=b.size()-256;
            for (unsigned i=0;i<8;++i) {
                auto p=b.data()+((span/8*i+span/16)&~Size(3));
                for (unsigned j=0;j<256;++j) {
                    const unsigned x=p[j];
                    nulls[j&1]+=x==0;
                    seen[j&3][x>>5] |= 1u<<(x&31);
                }
            }
            extra+=2048;
            // Sparse resources are often runs of long identical records.
            // Splitting them can destroy those runs despite a strong bias.
            const unsigned zeros=nulls[0]+nulls[1];
            for (unsigned i=0;i<4;++i)
                for (auto bits : seen[i]) distinct[i]+=std::popcount(bits);
            const unsigned even=distinct[0]+distinct[2], odd=distinct[1]+distinct[3];
            if (hint==Format::icu && (odd*2<even ||
                (nulls[0]>128 && nulls[1]>nulls[0]*5/4 && odd*5<even*4)))
                return plan(Kind::numeric,Filter::split2);
            if (zeros < 640) {
                if (std::max(even,odd)>320 && std::min(even,odd)*4<std::max(even,odd)*3)
                    return plan(Kind::numeric,Filter::split2);
                if (distinct[0]+distinct[1]>300 &&
                    distinct[2]+distinct[3]<(distinct[0]+distinct[1])/2)
                    return plan(Kind::numeric,Filter::split4);
            }
        }
        if (executable) return plan(Kind::binary);
    }
    if (s.zeros*5>n*2) return plan(Kind::binary);
    if (s.close[3]*2 > n && s.close[3] > s.close[1]+n/5 && s.close[3] > s.close[4])
        return plan(Kind::pixels,Filter::rgb);
    if (s.close[4]*2 > n && s.close[4] > s.close[1]+n/5 && s.steps[2]*2 < words)
        return plan(Kind::pixels,Filter::rgba);
    if (s.close[1]*4 > n*3 && s.zeros*10 < n && s.repeats*2 < words) return plan(Kind::numeric,Filter::delta1);
    if (s.ascii*10 > n*6) return plan(Kind::mixed);
    if (n >= 256 && s.repeats*5 < words && s.zeros*40 < n && s.close[1]*16 < n) {
        unsigned distinct = 0;
        std::array<unsigned,8> seen{};
        const Size last=b.size()-window;
        for (Size offset : {Size(0),last/3,last-last/3,last})
            for (auto x:b.subspan(offset & ~Size(7),window)) seen[x>>5]|=1u<<(x&31);
        for (auto mask : seen) distinct += std::popcount(mask);
        if (distinct >= 146) return plan(Kind::dense);
    }
    // Binary tables and code frequently repeat at irregular offsets.
    // Select a denser landmark using the existing sample, without an
    // extra pass over the block. Leave dense and zero-heavy data alone.
    auto binary=plan(Kind::binary);
    if(n==256 && s.zeros>=8 && s.ascii*5<n*2)binary.referenceAnchor=0x20;
    return binary;
}

} // namespace
Plan analyze(Bytes b, Format hint) noexcept {
    return classify<false>(b,hint==Format::unknown?identify(b):hint,nullptr);
}

Plan prepareFirst(Bytes block,Size prefix,PreparedBlock& prepared) noexcept {
    const auto head=block.first(std::min(prefix,block.size()));
    const auto format=identify(head);
    Plan rank,full;
    if(head.size()==block.size()) {
        full=rank=classify<false>(head,format,nullptr);
    } else {
        // PE, TIFF, ICO and WAVE can refer to header data beyond the prefix.
        const bool extended=head.size()<1024 || starts(head,"MZ") || starts(head,"II*\0") ||
            starts(head,"MM\0*") || starts(head,"\0\0\x01\0") || starts(head,"RIFF");
        const auto actual=extended?identify(block):format;
        FirstWindow shared;
        rank=classify<true>(head,format,&shared);
        // The mixed header-only formats and mono PCM use no body samples.
        // A sampled mixed verdict (e.g. text/binary) must be reconsidered.
        if(actual==format && head.size()>=128 &&
           ((rank.kind==Kind::mixed && !rank.sampled) || format==Format::pcm16))
            full=rank;
        else full=classify<true>(block,actual,&shared);
    }
    prepared={std::uint32_t(block.size()),full.recipe(),full.filter,Byte(full.format),true,{}};
    if(full.recipe()==Recipe::match && block.size()>=4)
        std::memcpy(&prepared.seed.word,block.data(),4);
    return rank;
}
bool forward(Filter f, Bytes in, Output out) noexcept { return transform<false>(f,in,out); }
bool inverse(Filter f, Bytes in, Output out) noexcept { return transform<true>(f,in,out); }
} // namespace fw3::ast
