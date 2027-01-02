#pragma once
#include "bits.hpp"

namespace g4 {
constexpr u32 maxWidth=13,alphabetSize=1u<<maxWidth;
struct Alphabet {
    u32 width,phase;
    bool valid(u32 n) const {
        return width>=2 && width<=maxWidth && phase<width && phase+(width<<width)<=n;
    }
};
struct AlphabetRank { Alphabet rule;float margin; };
struct AlphabetSamples {AlphabetRank rows[4];};
#if defined(G4_GPU)
void rankAlphabet(std::span<const Tape> x,AlphabetSamples *out);
#endif

// An ordered dictionary with constant time deletion and re-insertion.
// The answer indexes the remaining choices, not the original word value.
struct Vocabulary {
    u16 item[alphabetSize],where[alphabetSize];
    u32 remaining=0,size=0;
    void reset(u32 n) {
        for(u32 i=0;i<n;++i) item[i]=where[i]=u16(i);
        remaining=size=n;
    }
    bool used(u32 v) const {return where[v]>=remaining;}
    u32 choices(bool again) const {return again?size-remaining:remaining;}
    u32 rank(bool again,u32 v) const {return where[v]-(again?remaining:0);}
    u32 take(bool again,u32 r) {
        require(r<choices(again));
        const u32 i=again?remaining+r:r,v=item[i];
        if(!again) {
            --remaining;
            const u32 next=item[remaining];
            item[i]=u16(next);where[next]=u16(i);
            item[remaining]=u16(v);where[v]=u16(remaining);
        }
        return v;
    }
};
inline void putRank(Tape &out,u32 choices,u32 value) {
    require(value<choices);
    if(choices==1) return;
    const u32 k=std::bit_width(choices)-1,shortCodes=(2u<<k)-choices;
    if(value<shortCodes) out.put(value,k);
    else {
        out.put((value+shortCodes)>>1,k);
        out.put(value-shortCodes,1);
    }
}
inline u32 getRank(Reader &r,u32 choices) {
    require(choices!=0);
    if(choices==1) return 0;
    const u32 k=std::bit_width(choices)-1,shortCodes=(2u<<k)-choices;
    const u32 v=r.get(k);
    return v<shortCodes?v:2*v-shortCodes+r.get(1);
}
inline void putExceptions(Tape &out,const u8 *old,u32 size,u32 count) {
    const bool inverse=count>size/2;
    out.put(inverse,1);
    if(inverse) count=size-count;
    out.gamma(1+count);
    if(!count) return;
    const u32 k=std::bit_width(size/count)-1;
    u32 prev=0;
    for(u32 i=0;i<size;++i) {
        if(bool(old[i])!=inverse) {
            const u32 gap=i-prev;
            out.gamma((gap>>k)+1);out.put(gap,k);
            prev=i+1;
        }
    }
}
inline void readExceptions(Reader &r,u8 *old,u32 size) {
    const u32 inverse=r.get(1);
    const u32 count=r.gamma()-1;
    require(count<=size/2);
    std::memset(old,int(inverse),size);
    if(!count) return;
    const u32 k=std::bit_width(size/count)-1;
    u32 pos=0;
    for(u32 i=0;i<count;++i) {
        const u32 hi=r.gamma()-1;
        require(hi<=(size>>k));
        pos+=(hi<<k)+r.get(k);
        require(pos<size);
        old[pos++]=u8(1-inverse);
    }
}
inline Tape encodeAlphabet(const Tape &x,Alphabet a) {
    require(a.valid(x.n));
    const u32 span=1u<<a.width,step=span*a.width;
    Tape dst(x.n);
    dst.put(a.width,4);dst.put(a.phase,4);
    dst.append(x,0,a.phase);
    Vocabulary dict;
    u8 seen[alphabetSize],old[alphabetSize];
    u32 start=a.phase;
    for(;start+step<=x.n;start+=step) {
        std::memset(seen,0,span);
        u32 count=0;
        for(u32 i=0,p=start;i<span;++i,p+=a.width) {
            const u32 v=u32(x.at(p))&(span-1);
            old[i]=seen[v];count+=seen[v];seen[v]=1;
        }
        putExceptions(dst,old,span,count);
        dict.reset(span);
        for(u32 i=0,p=start;i<span;++i,p+=a.width) {
            const u32 v=u32(x.at(p))&(span-1);
            const bool again=old[i]!=0;
            const u32 r=dict.rank(again,v);
            putRank(dst,dict.choices(again),r);
            require(dict.take(again,r)==v);
        }
    }
    dst.append(x,start,x.n-start);
    return dst;
}
inline Tape decodeAlphabet(const Envelope &e) {
    Reader r{e.body};
    Alphabet a{r.get(4),r.get(4)};
    require(a.valid(e.n));
    Tape x(e.n);
    r.emit(x,a.phase);
    const u32 span=1u<<a.width,step=span*a.width;
    Vocabulary dict;
    u8 old[alphabetSize];
    while(x.n+step<=e.n) {
        readExceptions(r,old,span);
        dict.reset(span);
        for(u32 i=0;i<span;++i) {
            const bool again=old[i]!=0;
            const u32 v=dict.take(again,getRank(r,dict.choices(again)));
            x.put(v,a.width);
        }
    }
    r.emit(x,e.n-x.n);
    require(r.p==e.body.n);
    return x;
}
} // namespace g4
