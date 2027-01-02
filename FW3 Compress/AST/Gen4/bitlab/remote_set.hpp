#pragma once
#include "duet.hpp"
#include <numeric>
namespace g4 {
// The reference is neither adjacent to the target nor signaled to the
// compressor. All locations, unrelated padding and lengths are randomized.
struct RemoteTrial {
    Bytes bytes;
    struct Pair {
        u32 ref,a,b,end;
        std::array<u32,frameBits/1024> position{};
    };
    std::vector<Pair> pairs;
};
inline RemoteTrial remoteTrial(u32 count,Density c,u32 seed,u32 distractors=0) {
    RemoteTrial set;
    set.pairs.resize(count);
    std::mt19937_64 rng(seed);
    std::vector<u32> order(count);
    std::iota(order.begin(),order.end(),0);
    std::shuffle(order.begin(),order.end(),rng);
    auto append=[&](const Tape &x) {
        require(x.n==frameBits);
        const auto v=x.bytes();
        set.bytes.insert(set.bytes.end(),v.begin(),v.end());
    };
    for(u32 i=0;i<count+distractors;++i) append(noise(frameBits,rng()));
    for(u32 i=0;i<count;++i) {
        auto &p=set.pairs[i];
        p.ref=order[i];
        const auto x=Tape::read(View(set.bytes).subspan(size_t(p.ref)*byteCount(frameBits)),0,frameBits);
        const auto [den,kind]=c;
        p.a=u32(rng()%(frameBits/5));p.b=u32(rng()%(frameBits/5));
        const u32 stop=frameBits-u32(rng()%(frameBits/7));
        auto filler=noise(frameBits,rng());
        Tape y(frameBits);y.append(filler,0,p.b);
        u32 q=p.a;
        while(den && y.n<stop && q+512<frameBits) {
            const u32 length=kind==6?1+u32(rng()%(2*den-1)):den;
            const u32 n=std::min(length,stop-y.n);
            const u32 marker=(y.n+1023)/1024;
            const auto start=y.n;
            y.append(x,q,n);
            u32 a=0,b=0;
            if(kind==0) {if(rng()&1) ++a;else ++b;}
            else if(kind==1) {a=1+u32(rng()&1);b=3-a;}
            else if(kind==2 || kind==6) {a=1+u32(rng()%3);b=1+u32(rng()%3);}
            else if(kind==3) a=b=1;
            else if(kind==4) a=b=2;
            else if(kind==7) {a=1+u32(rng()%3);b=1+u32(rng()%3);if(rng()%10<3) ++a;}
            else if(kind==8) {
                a=1+u32(rng()%3);b=1+u32(rng()%3);
                if(rng()%100<i*80/count) {
                    if(i&1) ++a;else ++b;
                }
            }
            else require(false);
            b=std::min(b,stop-y.n);
            y.put(rng(),b);
            if(marker*1024<y.n) p.position[marker]=q+marker*1024-start;
            q+=n+a;
        }
        p.end=y.n;
        y.append(filler,y.n,frameBits-y.n);
        append(y);
    }
    return set;
}
constexpr Density distant[]={{32,0},{12,1},{8,1},{8,2},{4,4},{9,6},{13,7},{17,8},{0,5}};
}
