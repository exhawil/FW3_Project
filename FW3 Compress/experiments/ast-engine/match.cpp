#include "internal.hpp"
#include <algorithm>
#include <bit>
#include <cstring>

namespace fw3::ast::engine::detail {
namespace {
using Size = std::size_t;
std::uint32_t word(const Byte* p) noexcept {
    std::uint32_t x;
    std::memcpy(&x,p,sizeof x);
    return x;
}

Size common(const Byte* a, const Byte* b, Size n) noexcept {
    Size k=4;
    while (n-k>=8) {
        std::uint64_t x,y;
        std::memcpy(&x,a+k,8);
        std::memcpy(&y,b+k,8);
        if (auto diff=x^y) {
            if constexpr (std::endian::native==std::endian::little)
                return k+std::countr_zero(diff)/8;
            return k+std::countl_zero(diff)/8;
        }
        k+=8;
    }
    while (k<n && a[k]==b[k]) ++k;
    return k;
}

// One token per literal/match pair: LLL MMM DD. Length 7 carries a
// base-128 extension. A final literal-only token has zero low bits.
struct Writer {
    Output out;
    Size p=0;
    void extension(Size n) noexcept {
        n-=7;
        while (n>=128) {
            out[p++]=Byte(n|128);
            n>>=7;
        }
        out[p++]=Byte(n);
    }
    bool emit(Input literals,Size length,Size distance,Size last) noexcept {
        const Size l=literals.size(), m=length ? length-4 : 0;
        // Two extensions take at most three bytes each. Reserve once
        // rather than testing capacity on every byte. Marginal gains
        // smaller than this reserve can safely fall back to storage.
        if (l+11>out.size()-p) return false;
        const unsigned width=distance==0 || distance==last ? 0 :
            1u+(distance>255)+(distance>65535);
        out[p++]=Byte((std::min<Size>(l,7)<<5)|(std::min<Size>(m,7)<<2)|width);
        if (l>=7) extension(l);
        if (l<=4 && length) {
            // The following match guarantees four more readable bytes.
            std::memcpy(out.data()+p,literals.data(),4);
        } else if (l) std::memcpy(out.data()+p,literals.data(),l);
        p+=l;
        if (m>=7) extension(m);
        out[p]=Byte(distance);
        out[p+1]=Byte(distance>>8);
        out[p+2]=Byte(distance>>16);
        p+=width;
        return true;
    }
};

struct Reader {
    Input in;
    Size p=0;
    bool length(Size& value) noexcept {
        if (value!=7) return true;
        for (unsigned shift=0;shift<=14;shift+=7) {
            if (p==in.size()) return false;
            const auto x=in[p++];
            value+=Size(x&127)<<shift;
            if (!(x&128)) return shift==0 || x!=0;
        }
        return false;
    }
};
} // namespace

Size emitRuns(Input src,Output dst,std::span<const Repeat> repeats) noexcept {
    Writer writer{dst};
    Size cursor=0,last=0;
    for(auto r:repeats) {
        auto distance=r.destination-r.source;
        if(!writer.emit(src.subspan(cursor,r.destination-cursor),r.length,distance,last))return 0;
        cursor=r.destination+r.length;
        last=distance;
    }
    if(cursor<src.size() && !writer.emit(src.subspan(cursor),0,0,last))return 0;
    return writer.p;
}

Size pack(Input src, Output dst, Table& table,const MatchSeed* seed) noexcept {
    if (src.empty() || src.size()>limit) return 0;
    const unsigned bits=src.size()<16384 ? 12 : 15;
    std::fill_n(table.begin(),1u<<bits,0);
    Writer w{dst};
    Size start=0, last=0, i=0;
    unsigned misses=0;
    const auto hash=[&](std::uint32_t x) { return x*0x9e3779b1u; };
    const auto remember=[&](Size offset, std::uint32_t x) {
        const auto h=hash(x);
        auto& entry=table[h>>(32-bits)];
        const auto previous=entry;
        // The position needs only twenty bits. Cache the spare fingerprint
        // bits to reject collisions without reading a distant source word.
        entry=(h<<20)|std::uint32_t(offset+1);
        return ((previous^entry)>>20)==0 ? previous&0xfffffu : 0u;
    };
    // The first lookup in a cleared table is always a miss.
    if(seed && src.size()>=4) {
        remember(0,seed->word);
        i=misses=1;
    }
    while (i+4<=src.size()) {
        const auto x=word(src.data()+i);
        const Size prior=remember(i,x);
        Size d=0;
        if (last && misses<3 && word(src.data()+i-last)==x) d=last;
        else if (prior && word(src.data()+prior-1)==x) d=i+1-prior;
        if (!d) {
            // Increase the stride on long literal runs, then recover the
            // start of a skipped match by extending backwards.
            i+=1+std::min(63u,misses++>>4);
            continue;
        }
        while (i>start && i>d && src[i-1]==src[i-d-1]) --i;
        const Size len=common(src.data()+i,src.data()+i-d,src.size()-i);
        if (!w.emit(src.subspan(start,i-start),len,d,last)) return 0;
        last=d;
        i+=len;
        start=i;
        // Seed matches crossing the previous token boundary.
        if (i+2<=src.size()) remember(i-2,word(src.data()+i-2));
        misses=0;
    }
    if (start<src.size() && !w.emit(src.subspan(start),0,0,last)) return 0;
    return w.p;
}

bool unpack(Input src, Output dst) noexcept {
    if (dst.empty() || dst.size()>limit) return false;
    Reader r{src};
    Size out=0, last=0;
    while (r.p<src.size() && out<dst.size()) {
        const unsigned token=src[r.p++];
        Size l=token>>5, m=(token>>2)&7;
        // Common case: two short lengths, at most three offset bytes.
        // These bounds cover both speculative copies, including a second
        // copy whose prefix may have just been reconstructed.
        if (l<7 && m<7 && src.size()-r.p>=10 && dst.size()-out>=22 &&
            std::endian::native==std::endian::little) {
            const unsigned w=token&3;
            const auto dist=word(src.data()+r.p+l)&((1u<<(w*8))-1);
            const Size d=w ? dist : last;
            if (d>=8) {
                if (d>out+l || (w && !src[r.p+l+w-1])) return false;
                auto p=dst.data()+out;
                std::memcpy(p,src.data()+r.p,8);
                p+=l;
                std::memcpy(p,p-d,8);
                std::memcpy(p+8,p+8-d,8);
                r.p+=l+w;
                out+=l+m+4;
                last=d;
                continue;
            }
        }
        if (!r.length(l) || l>src.size()-r.p || l>dst.size()-out) return false;
        if (l<=8 && src.size()-r.p>=8 && dst.size()-out>=8)
            std::memcpy(dst.data()+out,src.data()+r.p,8);
        else if (l) std::memcpy(dst.data()+out,src.data()+r.p,l);
        out+=l;
        r.p+=l;
        if (r.p==src.size() && out==dst.size()) return (token&31)==0 && l!=0;
        if (!r.length(m)) return false;
        m+=4;
        const unsigned width=token&3;
        if (width>src.size()-r.p || m>dst.size()-out) return false;
        Size d=last;
        if (width) {
            if (src.size()-r.p>=4 && std::endian::native==std::endian::little) {
                d=word(src.data()+r.p)&((1u<<(width*8))-1);
                r.p+=width;
            } else {
                d=0;
                for (unsigned i=0;i<width;++i) d|=Size(src[r.p++])<<(8*i);
            }
        }
        if (!d || d>out || (width && !src[r.p-1])) return false;
        last=d;
        auto p=dst.data()+out;
        if (d>=8 && m<=16 && dst.size()-out>=16) {
            std::memcpy(p,p-d,8);
            std::memcpy(p+8,p+8-d,8);
        } else if (d==1) std::memset(p,p[-1],m);
        else {
            // Each copy uses only bytes already reconstructed. Doubling
            // avoids byte-at-a-time loops for short overlapping patterns.
            Size copied=std::min(d,m);
            std::memcpy(p,p-d,copied);
            while (copied<m) {
                const Size n=std::min(copied,m-copied);
                std::memcpy(p+copied,p,n);
                copied+=n;
            }
        }
        out+=m;
    }
    return out==dst.size() && r.p==src.size();
}
} // namespace fw3::ast::engine::detail
