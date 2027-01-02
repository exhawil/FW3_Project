#pragma once
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <limits>
#include <span>
#include <stdexcept>
#if defined(G4_DEBUG_LOC) && !defined(__CUDACC__)
#include <source_location>
#include <string>
#endif
#include <vector>
#if defined(_M_X64)
#include <intrin.h>
#elif defined(__SSE4_2__) && defined(__x86_64__)
#include <nmmintrin.h>
#endif

namespace g4 {
using u8 = uint8_t;
using u16 = uint16_t;
using u32 = uint32_t;
using u64 = uint64_t;
using Bytes = std::vector<u8>;
using View = std::span<const u8>;
constexpr u32 frameBits = 1u << 19;
constexpr u32 byteCount(u32 n) { return (n+7)/8; }
constexpr u32 wordCount(u32 n) { return (n+63)/64; }
constexpr u64 lo(u32 n) { return n == 64 ? ~0ull : (1ull<<n)-1; }
#if defined(G4_DEBUG_LOC) && !defined(__CUDACC__)
inline void require(bool ok,std::source_location loc=std::source_location::current()) {
    if(!ok) throw std::runtime_error(std::string(loc.file_name())+" "+std::to_string(loc.line()));
}
#else
inline void require(bool ok) { if (!ok) throw std::runtime_error("invalid G4 bit frame"); }
#endif

inline u32 crc32c(View s) {
    u32 r = ~0u;
#if !defined(G4_REFERENCE) && (defined(_M_X64) || (defined(__SSE4_2__) && defined(__x86_64__)))
#if defined(_M_X64)
    static const bool hw = []{int x[4]; __cpuid(x,1); return (x[2] & (1<<20))!=0;}();
#else
    constexpr bool hw = true;
#endif
    if (hw) {
        while (s.size() >= 8) {
            u64 v; std::memcpy(&v,s.data(),8);
            r = (u32)_mm_crc32_u64(r,v);
            s = s.subspan(8);
        }
        for (u8 v : s) r = _mm_crc32_u8(r,v);
        return ~r;
    }
#endif
    static constexpr auto table = [] {
        std::array<u32,256> a{};
        for (u32 i=0;i<256;++i) {
            u32 x=i;
            for (u32 j=0;j<8;++j) x = (x>>1)^((0u-(x&1))&0x82f63b78u);
            a[i]=x;
        }
        return a;
    }();
    for (u8 x : s) r=(r>>8)^table[(r^x)&255];
    return ~r;
}

struct Borrowed {
    View v;
    u32 n=0;
    Borrowed()=default;
    explicit Borrowed(View bytes):v(bytes),n(u32(bytes.size()*8)) {require(bytes.size()<=byteCount(frameBits));}
    u64 at(u32 p) const {
        if(p>=n) return 0;
        const u32 offset=p>>3,shift=p&7;
        const size_t len=v.size()-offset;
        const u8 *ptr=v.data()+offset;
        u64 x=0;
        if constexpr(std::endian::native==std::endian::little)
            std::memcpy(&x,ptr,std::min<size_t>(8,len));
        else for(u32 j=0;j<std::min<size_t>(8,len);++j) x|=u64(ptr[j])<<(8*j);
        return (x>>shift)|(shift && len>8?u64(ptr[8])<<(64-shift):0);
    }
};
// Only the first n bits have meaning. Two zero words allow unaligned, bounded lookahead.
struct Tape {
    u32 n=0;
    std::vector<u64> w;
    explicit Tape(u32 capacity=0) : w(wordCount(capacity)+2,0) {}
    u64 at(u32 i) const {
        const u32 k=i>>6, s=i&63;
        return s ? (w[k]>>s)|(w[k+1]<<(64-s)) : w[k];
    }
    static Tape read(View v,u32 offset,u32 count) {
        require(offset<8 && count<=frameBits && v.size()>=byteCount(count+offset));
        Tape t(count);
        t.n=count;
        if (!count) return t;
        const u32 nb=byteCount(count+offset);
        if constexpr(std::endian::native==std::endian::little) std::memcpy(t.w.data(),v.data(),nb);
        else for(u32 i=0;i<nb;++i) t.w[i>>3]|=u64(v[i])<<(8*(i&7));
        const u32 m=wordCount(count);
        if(offset) for(u32 i=0;i<m;++i) t.w[i]=(t.w[i]>>offset)|(t.w[i+1]<<(64-offset));
        t.w[m]=0;
        if(count&63) t.w[m-1]&=lo(count&63);
        return t;
    }
    Bytes bytes() const {
        Bytes b(byteCount(n));
        if constexpr(std::endian::native==std::endian::little) {
            if(n) std::memcpy(b.data(),w.data(),b.size());
        } else for(u32 i=0;i<b.size();++i) b[i]=u8(w[i>>3]>>(8*(i&7)));
        return b;
    }
    u32 crc() const {
        if constexpr(std::endian::native==std::endian::little)
            return crc32c({reinterpret_cast<const u8*>(w.data()),byteCount(n)});
        else return crc32c(bytes());
    }
    void put(u64 v,u32 bits) {
        if (!bits) return;
        const u32 k=n>>6,s=n&63;
        if(k+1>=w.size()) w.resize(w.size()*2);
        v&=lo(bits);
        w[k]|=v<<s;
        if(s+bits>64) w[k+1]=v>>(64-s);
        n+=bits;
    }
    template<class Source> void append(const Source &src,u32 start,u32 len) {
        while(len>=64) {put(src.at(start),64);start+=64;len-=64;}
        if(len) put(src.at(start),len);
    }
    void copy(u32 d,u32 len) {
        require(d>0 && d<=n);
#if defined(G4_REFERENCE)
        while(len--) put(at(n-d),1);
#else
        // Doubling makes even a one-bit period cheap to restore.
        while(d<64 && d<len) { put(at(n-d),d); len-=d; d+=d; }
        append(*this,n-d,len);
#endif
    }
    void gamma(u32 x) {
        const u32 k=std::bit_width(x)-1;
        put((1ull<<k)|(u64(x^(1u<<k))<<(k+1)),2*k+1);
    }
    bool operator==(const Tape &other) const {
        return n==other.n && !std::memcmp(w.data(),other.w.data(),wordCount(n)*sizeof(u64));
    }
};
struct Reader {
    const Tape &t;
    u32 p=0;
    u32 get(u32 bits) {
        require(bits<=32 && bits<=t.n-p);
        u32 x=u32(t.at(p)&lo(bits));p+=bits;return x;
    }
    u32 gamma() {
        const u64 a=t.at(p);
        const u32 k=std::countr_zero(a);
        require(k<=19 && 2*k+1<=t.n-p);
        p+=2*k+1;
        return (1u<<k)|u32((a>>(k+1))&lo(k));
    }
    void emit(Tape &out,u32 len) {
        require(len<=t.n-p);
        out.append(t,p,len);
        p+=len;
    }
};
inline u32 gammaBits(u32 x) { return 2*std::bit_width(x)-1; }
inline u32 prefix(const Tape &t,u32 a,u32 b,u32 limit) {
    u32 j=0;
    while (j<limit) {
        const u64 v=t.at(a+j)^t.at(b+j);
        if(v) return std::min(limit,j+u32(std::countr_zero(v)));
        j+=64;
    }
    return limit;
}
inline u32 suffix(const Tape &t,u32 a,u32 b,u32 limit) {
    u32 j=0;
    while(limit-j>=64) {
        const u64 v=t.at(a-j-64)^t.at(b-j-64);
        if(v) return j+std::countl_zero(v);
        j+=64;
    }
    if(limit==j) return j;
    const u32 k=limit-j;
    return j+std::min(k,u32(std::countl_zero((t.at(a-limit)^t.at(b-limit))<<(64-k))));
}

inline void little(Bytes &b,u32 p,u64 x,u32 len) {
    for(u32 i=0;i<len;++i) b[p+i]=u8(x>>(8*i));
}
inline u64 loadLE(View b,u32 p,u32 len) {
    u64 v=0;
    for(u32 i=0;i<len;++i) v|=u64(b[p+i])<<(8*i);
    return v;
}
constexpr u32 overhead=16;
enum Mode : u32 { Raw, Exact, Bridge, Delta, Phase, Predict, Layers, Weave, ScoutWeave, Vocab, Script, Joined, Blended, External, Ledger, Synthetic, Echo, Cursors, Trust, HistTrust, Mesh, PatchMesh, Lifted, Mirrored, Tracked, Masked, Foreign, Guided, Spanning, SpanningGuide, MaxMode };
struct Packet {
    u32 mode;
    u32 bits;
    Bytes data;
};
inline Packet seal(const Tape &src,const Tape &body,u32 mode) {
    require(body.n<=src.n && mode<MaxMode);
    Bytes out(overhead+byteCount(body.n));
    little(out,0,0xb4d2u|(u64(mode)<<16)|(u64(src.n)<<24)|(u64(body.n)<<44),8);
    little(out,8,src.crc(),4);
    if(body.n) {
        if constexpr(std::endian::native==std::endian::little)
            std::memcpy(out.data()+12,body.w.data(),out.size()-overhead);
        else {const auto b=body.bytes();std::copy(b.begin(),b.end(),out.begin()+12);}
    }
    // The last four octets protect all preceding octets, including the bit lengths.
    little(out,u32(out.size()-4),crc32c(View(out).first(out.size()-4)),4);
    return {mode,body.n,std::move(out)};
}
struct Envelope {u32 mode,n,crc;Tape body;};
inline Envelope open(View b) {
    require(b.size()>=overhead && b.size()<=overhead+byteCount(frameBits));
    const u64 h=loadLE(b,0,8);
    const u32 mode=(h>>16)&255u, n=(h>>24)&0xfffffu, m=u32(h>>44);
    require((h&65535)==0xb4d2 && mode<MaxMode && n<=frameBits && m<=n &&
            b.size()==overhead+byteCount(m) && (mode!=Raw || n==m));
    require(loadLE(b,u32(b.size()-4),4)==crc32c(b.first(b.size()-4)));
    if(m&7) require((b[11+byteCount(m)]>>(m&7))==0);
    return {mode,n,u32(loadLE(b,8,4)),Tape::read(b.subspan(12),0,m)};
}
} // namespace g4
