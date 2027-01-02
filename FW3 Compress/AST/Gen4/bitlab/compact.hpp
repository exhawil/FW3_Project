#pragma once
#include "prior.hpp"
#include <memory>
namespace g4 {
inline int correlation(const Tape &x) {
    constexpr u32 size=1<<13;
    require(x.n>=65536 && x.n<=frameBits);
    std::array<u16,size> count{};
    std::array<int,size> skew{};
    int matches=0;
    u32 pairs=0;
    for(u32 j=0;j<256;++j) {
        const u32 start=j*(x.n-141)/255;
        u32 state=u32(x.at(start))&(size-1);
        for(u32 p=start+13;p<start+141;++p) {
            const u32 b=u32(x.w[p>>6]>>(p&63))&1;
            const int y=b?1:-1;
            pairs+=count[state]++;
            matches+=skew[state]*y;
            skew[state]+=y;
            state=(state>>1)|(b<<12);
        }
    }
    return int(int64_t(matches)*1024/std::max(pairs,1u));
}
// Two decaying 4-bit counts index a precomputed affine update. A long
// history needs only a single byte, including its unseen state.
struct Adjustment {
    u32 offset;
    u16 k;
    u8 next[2];
    u32 apply(u32 prior) const {return (offset+k*prior)>>15;}
};
using Palette=std::array<Adjustment,256>;
constexpr Palette paint(u32 weight) {
    Palette a{};
    for(u32 i=0;i<a.size();++i) {
        const u32 z=i&15,o=i>>4,n=z+o+weight;
        a[i].offset=((z*scale<<15)+n/2)/n+16384;
        a[i].k=u16(((weight<<15)+n/2)/n);
        for(u32 b=0;b<2;++b) {
            u32 r=z+1-b,s=o+b;
            if(r>=16 || s>=16) {r=(r+1)/2;s=(s+1)/2;}
            a[i].next[b]=u8(r+(s<<4));
        }
    }
    return a;
}
constexpr auto palettes=[] {
    std::array<Palette,10> a{};
    for(u32 j=0;j<a.size();++j) a[j]=paint(1u<<j);
    return a;
}();
constexpr Prior compactRules[]={
    {4, 9,15,  8, 16, 16}, {6,12,18,  8, 16, 16}, {6,12,18, 32, 32, 32},
    {4,12,20, 16, 16,  8}, {6,13,20, 16,  8,  4}, {6,13,20,128, 64, 32},
    {6,13,20,256,128,128}, {6,13,20, 64, 32, 16}, {6,13,21, 16,  8,  4},
    {6,13,22, 16,  8,  4}, {6,14,20, 16, 16,  4}, {5,12,19, 16,  8,  4},
    {3, 9,16,512,256,128}, {3, 9,16,128, 64, 32}, {6,12,18,256,128,128},
    {5,11,17,512,256,128}
};
template<bool encode,class X,class IO> void compactBits(IO &io,X &x,u32 n,Prior rule) {
    std::vector<Vote> a(1u<<rule.a),b(1u<<rule.b);
    std::vector<u8> c(1u<<rule.c);
    const auto &map=palettes[std::countr_zero(rule.high)];
#if defined(G4_LOOK)
    const u32 mask0=(1u<<rule.a)-1,mask1=(1u<<rule.b)-1,full=(1u<<rule.c)-1;
#else
    const u32 width=rule.c,sub0=width-rule.a,sub1=width-rule.b;
#endif
    u32 history=0;
    for(u32 j=0;j<wordCount(n);++j) {
        u64 value=0;
        if constexpr(encode) value=x.w[j];
        const u32 bits=std::min(n-64*j,64u);
        for(u32 k=0;k<bits;++k) {
#if defined(G4_LOOK)
            // All histories reachable in six more steps share their high bits.
            // Read the common cache line before the next six bits are known.
#if G4_LOOK>0 && (defined(_M_X64) || defined(__SSE__))
            _mm_prefetch(reinterpret_cast<const char*>(c.data()+((history<<G4_LOOK)&full)+(1u<<(G4_LOOK-1))),_MM_HINT_T0);
#endif
            auto &s=a[history&mask0];
            auto &m=b[history&mask1];
#else
            auto &s=a[history>>sub0];
            auto &m=b[history>>sub1];
#endif
            auto &h=c[history];
            const auto record=map[h];
            u32 p=record.apply(m.adjust(s.adjust(scale/2,rule.base),rule.middle));
            p=std::clamp(p,1u,scale-1);
            u32 bit;
            if constexpr(encode) {
                bit=u32(value>>k)&1;
                io.events.push_back(u16(p+(bit<<probBits)));
            } else {
                bit=io.ans.pop(p,io.r);
                value|=u64(bit)<<k;
            }
            s.add(bit);m.add(bit);h=record.next[bit];
#if defined(G4_LOOK)
            history=((history<<1)|bit)&full;
#else
            history=(history>>1)|(bit<<(width-1));
#endif
        }
        if constexpr(!encode) x.put(value,bits);
    }
}
struct BatchEncoder {
    std::unique_ptr<u16[]> events;
    explicit BatchEncoder(size_t count):events(std::make_unique_for_overwrite<u16[]>(count)) {}
    void finish(Tape &out,u32 size) {
        static_assert(digit==15);
        std::unique_ptr<u16[]> digits=std::make_unique_for_overwrite<u16[]>(size);
        u32 at=size,state=floorState;
        for(u32 p=size;p;) {
            const u32 e=events[--p],bit=e>>probBits,z=e&(scale-1);
            const u32 freq=bit?scale-z:z;
            if(state>=freq*((floorState>>probBits)<<digit)) {
                digits[--at]=u16(state&32767);state>>=digit;
            }
            state+=quotient(state,freq)*(scale-freq)+(bit?z:0);
        }
        out.put(state,31);
        for(;at+4<=size;at+=4) {
            const auto *v=digits.get()+at;
            out.put(v[0]|(u64(v[1])<<15)|(u64(v[2])<<30)|(u64(v[3])<<45),60);
        }
        for(;at<size;++at) out.put(digits[at],15);
    }
};
template<unsigned lanes,bool encode,class X,class IO>
void parallelBits(IO &io,X &x,u32 n,Prior rule) {
    const size_t size=size_t(1)<<rule.c;
    std::vector<Vote> a(1u<<rule.a),b(1u<<rule.b);
    std::vector<u8> memory(size+63);
    auto *c=memory.data()+((0u-uintptr_t(memory.data()))&63);
    const auto &map=palettes[std::countr_zero(rule.high)];
    const u32 mask0=(1u<<rule.a)-1,mask1=(1u<<rule.b)-1,full=(1u<<rule.c)-1;
    const u32 span=(wordCount(n)+lanes-1)/lanes;
    u32 history[lanes]{};
    for(u32 j=0;j<span;++j) {
        u64 value[lanes]{};
        if constexpr(encode) for(u32 i=0;i<lanes;++i) {
            if(i*span+j<wordCount(n)) value[i]=x.w[i*span+j];
        }
        for(u32 k=0;k<64;++k) {
            u32 prob[lanes];
            for(u32 i=0;i<lanes;++i) {
                const u32 h=history[i];
#if defined(_M_X64) || defined(__SSE__)
#if defined(G4_DIRECT)
                if constexpr(encode) {
                    const u32 path=u32((value[i]>>k)&63);
                    const u32 future=((path&1)<<5)|((path&2)<<3)|((path&4)<<1)|
                                     ((path&8)>>1)|((path&16)>>3)|((path&32)>>5);
                    _mm_prefetch(reinterpret_cast<const char*>(c+(((h<<12)|(future<<6))&full)),_MM_HINT_T0);
                } else
#endif
                    _mm_prefetch(reinterpret_cast<const char*>(c+((h<<6)&full)),_MM_HINT_T0);
#endif
                const auto &s=a[h&mask0],&m=b[h&mask1];
                prob[i]=std::clamp(map[c[h]].apply(m.adjust(s.adjust(scale/2,rule.base),rule.middle)),1u,scale-1);
            }
            for(u32 i=0;i<lanes;++i) {
                u32 bit;
                if constexpr(encode) {
                    bit=u32(value[i]>>k)&1;
                    if constexpr(std::is_same_v<IO,BatchEncoder>) io.events[(64*j+k)*lanes+i]=u16(prob[i]+(bit<<probBits));
                    else io.events.push_back(u16(prob[i]+(bit<<probBits)));
                } else {
                    bit=io.ans.pop(prob[i],io.r);
                    value[i]|=u64(bit)<<k;
                }
                const u32 h=history[i];
                a[h&mask0].add(bit);b[h&mask1].add(bit);c[h]=map[c[h]].next[bit];
                history[i]=((h<<1)|bit)&full;
            }
        }
        if constexpr(!encode) for(u32 i=0;i<lanes;++i) {
            const u32 word=i*span+j;
            if(word>=wordCount(n)) require(!value[i]);
            else {
                if(word+1==wordCount(n) && n%64) require(!(value[i]>>(n%64)));
                x.w[word]=value[i];
            }
        }
    }
    if constexpr(!encode) x.n=n;
}
inline Tape mesh(const Tape &x,u32 id) {
    require(id<std::size(compactRules));
    Tape b(x.n);b.put(id,4);
    Decisions io;io.events.reserve(x.n+256);
    parallelBits<4,true>(io,x,x.n,compactRules[id]);
    io.finish(b);return b;
}
inline Tape undoMesh(const Envelope &e) {
    Tape out(e.n);Reader r{e.body};
    const u32 id=r.get(4);
    require(id<std::size(compactRules));
    Restore io(r);
    parallelBits<4,false>(io,out,e.n,compactRules[id]);
    io.ans.finish(r);return out;
}
inline Tape compact(const Tape &x,u32 id) {
    require(id<std::size(compactRules));
    Tape b(x.n);b.put(id,4);
#if defined(G4_DIRECT)
    const u32 count=((wordCount(x.n)+G4_LANES-1)/G4_LANES)*64*G4_LANES;
    BatchEncoder io(count);
    parallelBits<G4_LANES,true>(io,x,x.n,compactRules[id]);
    io.finish(b,count);return b;
#else
    Decisions io;io.events.reserve(x.n+256);
#if defined(G4_LANES)
    parallelBits<G4_LANES,true>(io,x,x.n,compactRules[id]);
#else
    compactBits<true>(io,x,x.n,compactRules[id]);
#endif
    io.finish(b);return b;
#endif
}
inline Tape undoCompact(const Envelope &e) {
    Tape out(e.n);Reader r{e.body};
    const u32 id=r.get(4);
    require(id<std::size(compactRules));
    Restore io(r);
#if defined(G4_LANES)
    parallelBits<G4_LANES,false>(io,out,e.n,compactRules[id]);
#else
    compactBits<false>(io,out,e.n,compactRules[id]);
#endif
    io.ans.finish(r);return out;
}
}
