#pragma once
#include "samples.hpp"
namespace g4 {
struct Duet {
    Tape data;
    std::array<u32,frameBits/1024> distance{};
    u32 source=0, start=0, size=0, inserted=0, dropped=0, joint=0, flips=0, longest=0;
};
struct Density {
    u32 scale,kind;
};
inline constexpr Density cases[]={{64,0},{32,0},{16,0},{12,0},{8,0},{5,0},
                                 {12,1},{8,1},{12,2},{8,2},{12,3},{4,4},{0,5}};
// Deliberately artificial challenge. The two sections are unaligned, separated
// by independent bits, and neither endpoint nor the edit log is given to pack().
inline Duet duet(u32 seed,Density test) {
    std::mt19937_64 rng(seed);
    auto data=noise(frameBits,rng());
    Duet d;
    d.start=frameBits/2+u32(rng()%18001);
    d.source=u32(rng()%11003);
    d.size=frameBits-d.start-u32(rng()%5001);
    const auto [den,kind]=test;
    u32 q=d.source;
    Tape result(frameBits);result.append(data,0,d.start);
    while(result.n<d.start+d.size && q+256<d.start) {
        const u32 n=den?den:1;
        const u32 run=std::min({n,(d.start+d.size)-result.n,d.start-q});
        const u32 origin=result.n,lag=origin-q;
        result.append(data,q,run);q+=run;
        d.longest=std::max(d.longest,run);
        const u32 marker=(origin+1023)/1024;
        if(marker*1024<result.n) d.distance[marker]=lag;
        if(result.n==d.start+d.size) break;
        u32 a=0,b=0;
        if(kind==0) { // varying signs, 1 bit each, no constant alignment
            if(rng()&1) ++a;else ++b;
        } else if(kind==1) {
            a=1+u32(rng()&1);b=3-a;
        } else if(kind==2) {
            a=1+u32(rng()%3);b=1+u32(rng()%3);
        } else if(kind==3) {
            a=1;b=1;
        } else if(kind==4) {
            a=2;b=2;
        } else break;
        b=std::min(b,d.start+d.size-result.n);
        d.dropped+=a;d.inserted+=b;d.joint+=a && b;
        if(a!=b) ++d.flips;
        result.put(rng(),b);q+=a;
        if(marker*1024<result.n) d.distance[marker]=lag;
    }
    if(!den) {
        d.size=0;
        d.distance.fill(0);
        d.data=std::move(data);
    } else {
        d.size=result.n-d.start;
        result.append(data,result.n,frameBits-result.n);
        d.data=std::move(result);
    }
    return d;
}
inline std::vector<Duet> challengeSet(Density test,u32 count,u32 base) {
    std::vector<Duet> examples;
    for(u32 i=0;i<count;++i) examples.push_back(duet(base+101*i,test));
    return examples;
}
}
