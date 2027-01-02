#pragma once
#include "phase.hpp"
#include "lags.hpp"
#include <array>

namespace g4 {
constexpr u32 maxTaps=11, maxDist=32768;
constexpr u32 entryCount=1u<<maxTaps;
enum Book : u32 { Stored, Online, Rebuilt };
struct Key {
    u32 size=0;
    u32 lag[maxTaps]{};
    u32 entries() const {return 1u<<size;}
    bool valid() const {
        if(size>maxTaps) return false;
        u32 prev=0;
        for(u32 j=0;j<size;++j) {
            if(lag[j]<=prev || lag[j]>maxDist) return false;
            prev=lag[j];
        }
        return true;
    }
    bool has(u32 d) const {
        for(u32 i=0;i<size;++i) if(lag[i]==d) return true;
        return false;
    }
    void add(u32 d) {
        require(size<maxTaps && d && d<=maxDist && !has(d));
        u32 k=size++;
        while(k && lag[k-1]>d) {lag[k]=lag[k-1];--k;}
        lag[k]=d;
    }
    // Append the content of selected earlier positions before the current bit.
    // Earlier positions beyond the beginning of this frame contribute zero.
    u32 gather(const Tape &x,u32 p) const {
        u32 code=0;
        for(u32 j=0;j<size;++j) {
            const u32 d=lag[j];
            if(d<=p) code|=u32((x.w[(p-d)>>6]>>((p-d)&63))&1)<<j;
        }
        return code;
    }
    bool operator==(const Key&) const=default;
};

// A key can also be reconstructed without transmitting any distances.
// Use only a literal prefix. Ties resolve to the shortest distance.
constexpr u32 pilot=16384;
inline Key rebuildKey(const Tape &x) {
    require(x.n>=pilot);
    struct Entry {u32 score,lag;};
    std::array<Entry,256> rank{};
    for(u32 d=1;d<=rank.size();++d) {
        u32 diff=0;
        for(u32 p=256;p<pilot;p+=64) diff+=std::popcount(x.at(p)^x.at(p-d));
        rank[d-1]={std::max(diff,pilot-256-diff),d};
    }
    std::partial_sort(rank.begin(),rank.begin()+7,rank.end(),[](Entry a,Entry b) {
        return a.score!=b.score?a.score>b.score:a.lag<b.lag;
    });
    Key k;
    for(u32 d=1;d<=4;++d) k.add(d);
    for(u32 j=0;j<7 && k.size<9;++j) if(!k.has(rank[j].lag)) k.add(rank[j].lag);
    return k;
}
struct Rolling {
    u32 total=2,zero=1;
    u32 value() const {return std::clamp((zero*scale+total/2)/total,1u,scale-1);}
    void put(u32 bit) {
        total++;zero+=1-bit;
        if(total>=4096) {
            const u32 old=total-zero;
            zero=(zero+1)/2;total=zero+(old+1)/2;
        }
    }
};
struct DictFit {
    Key key;
    Book book=Stored;
    std::vector<u16> path;
    u16 table[entryCount]{};
    double bits=0;
    u32 start() const {return book==Rebuilt?pilot:0;}
};
// Compare the transmitted table, synchronized online counts, and complete
// regeneration of both the key and the table from already restored input.
inline void train(const Tape &x,Key key,Book book,DictFit &f) {
    require(book<=Rebuilt && (book!=Rebuilt || x.n>=pilot));
    if(book==Rebuilt) key=rebuildKey(x);
    require(key.valid());
    f.key=key;f.book=book;
    f.bits=2+31+(book==Rebuilt?pilot:4+15*key.size);
    if(book==Stored) f.bits+=probBits*key.entries();
    f.path.resize(x.n);
    std::array<Counts,entryCount> h{};
    std::array<Rolling,entryCount> live{};
    for(u32 i=0;i<x.n;++i) {
        const u32 k=key.gather(x,i);
        const u32 b=u32(x.w[i>>6]>>(i&63))&1;
        if(book==Stored) {
            ++h[k].n;h[k].zero+=1-b;
            f.path[i]=u16(k);
        } else {
            f.path[i]=u16(live[k].value());
            live[k].put(b);
        }
    }
    if(book==Stored) {
        for(u32 k=0;k<key.entries();++k) {
            const u32 a=freq(h[k]);
            f.table[k]=u16(a);
            if(h[k].n) f.bits+=double(h[k].n)*probBits-h[k].zero*std::log2(a)-(h[k].n-h[k].zero)*std::log2(scale-a);
        }
    }
}
inline Tape encodeDict(const Tape &x,const DictFit &f) {
    require(f.path.size()==x.n);
    Tape out(x.n);
    out.put(f.book,2);
    if(f.book==Rebuilt) out.append(x,0,pilot);
    else {
        out.put(f.key.size,4);
        for(u32 j=0;j<f.key.size;++j) out.put(f.key.lag[j]-1,15);
    }
    if(f.book==Stored) for(u32 i=0;i<f.key.entries();++i) out.put(f.table[i],probBits);
    WriterANS ans(x.n);
    for(u32 j=x.n;j>f.start();) {
        --j;
        const u32 b=u32(x.w[j>>6]>>(j&63))&1;
        ans.push(b,f.book==Stored?f.table[f.path[j]]:f.path[j]);
    }
    ans.finish(out);
    return out;
}
inline Tape decodeDict(const Envelope &e) {
    Reader r{e.body};
    Tape x(e.n);
    const u32 book=r.get(2);
    require(book<=Rebuilt);
    Key key;
    if(book==Rebuilt) {
        require(e.n>=pilot);
        r.emit(x,pilot);
        key=rebuildKey(x);
    } else {
        key.size=r.get(4);
        require(key.size<=maxTaps);
        for(u32 j=0;j<key.size;++j) key.lag[j]=r.get(15)+1;
        require(key.valid());
    }
    std::array<u16,entryCount> table{};
    std::array<Rolling,entryCount> live{};
    if(book==Stored) for(u32 i=0;i<key.entries();++i) {
        table[i]=u16(r.get(probBits));
        require(table[i]!=0);
    }
    if(book==Rebuilt) for(u32 i=0;i<pilot;++i) live[key.gather(x,i)].put(x.at(i)&1);
    ReaderANS ans(r);
    while(x.n<e.n) {
        const u32 k=key.gather(x,x.n);
        const u32 b=ans.pop(book==Stored?table[k]:live[k].value(),r);
        if(book!=Stored) live[k].put(b);
        x.put(b,1);
    }
    ans.finish(r);
    return x;
}
} // namespace g4
