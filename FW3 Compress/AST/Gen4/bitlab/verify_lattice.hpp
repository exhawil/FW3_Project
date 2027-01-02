#pragma once
#include "duet.hpp"
namespace g4 {
void verifyCloud() {
    std::mt19937_64 rng(671834);
    for(u32 id=0;id<std::size(clouds);++id) {
        for(u32 tail:{1u,2u,19u,63u,64u,65u,1013u,1024u}) {
            for(u32 lag:{16u,17u,101u,1016u,1024u}) {
                const auto x=noise(2048+tail,rng());
                Corridor v;
                v.first=1;v.count=2;
                v.lag[0]=lag;v.lag[1]=rng()%2?16:2048;
                const auto b=routeCode<16>(x,v,id);
                require(b==routeCode<16,false>(x,v,id));
                const Envelope e{Tracked,x.n,0,b};
                require(undoRoute<16>(e)==x && undoRoute<16,false>(e)==x);
                good+=3;
            }
        }
    }
    // Recovery of two-sided changes with no edit positions in the file.
    const auto x=duet(314155,{9,1});
    Corridor c;
    c.first=(x.start+1023)/1024;
    c.count=(x.start+x.size)/1024-c.first;
    for(u32 i=0;i<c.count;++i) c.lag[i]=x.distance[c.first+i];
    const auto id=learnRoute(x.data,c);
    const auto b=routeCode<16>(x.data,c,id);
    require(b==routeCode<16,false>(x.data,c,id));++good;
    checkPacked(x.data,b,Tracked);
    const auto reset=[&](u32 start,u32 n,u32 bits) {
        auto t=b;
        t.w[0]=(t.w[0]&~(lo(n)<<start))|(u64(bits)<<start);
        mustFail([&]{decode(seal(x.data,t,Tracked).data);});
    };
    reset(0,9,0);reset(9,9,511);reset(18,4,15);
    reset(22,19,0);reset(22,19,15);reset(22,19,frameBits-1);
    // Highest legal number of tracks and maximal lag changes.
    const auto wide=noise(frameBits,rng());
    c.first=1;c.count=tracks-1;
    for(u32 k=0;k<c.count;++k) c.lag[k]=(k&1)?16:1024*(k+1);
    auto packed=routeCode<16>(wide,c,0);
    require(undoRoute<16>({Tracked,wide.n,0,std::move(packed)})==wide);++good;
}
void verifyMasks() {
    std::mt19937_64 rng(83715786);
    for(u32 w=1;w<=64;++w) for(u32 phase=0;phase<64;++phase) {
        const u64 mask=lo(w);
        const u64 known=(phase==0?mask:rng()&mask)|1;
        const u64 invert=rng()&known;
        const u32 dist=w+u32(rng()%129),start=256+phase;
        const Stencil s{start,dist,w,97*w,known,invert};
        auto x=noise(start,rng());
        for(u32 i=0;i<97;++i) {
            x.put(((x.at(x.n-dist)&known)^invert)|(rng()&~known),w);
            auto v=rng()&mask;
            require(fillBits(thinBits(v,known),known)==(v&known));
        }
        x.put(rng(),phase);
        auto b=applyStencil(x,s);
        require(undoStencil({Masked,x.n,0,b})==x);
        ++good;
        if(w==64 && !phase) {
            checkPacked(x,b,Masked);
            for(u32 k:{0u,19u}) {
                auto y=b;
                y.w[0]&=~(lo(19)<<k);
                mustFail([&]{decode(seal(x,y,Masked).data);});
            }
            b.w[0]&=lo(63);b.w[1]&=~lo(63);
            mustFail([&]{decode(seal(x,b,Masked).data);});
        }
    }
}
void verifySectors() {
#if defined(G4_SECTORS)
    std::mt19937 rng(8723);
    const auto x=noise(frameBits,77);
    const auto a=seal(x,x,Raw);
    Removal r;r.tier=1;r.pieces.push_back({0,0,frameBits});
    const auto e=seal(x,wrap(r,Raw,Tape()),External);
    std::vector<Packet> input;
    Bytes src;
    auto put=[&](const Tape &data,const Packet &b) {
        const auto s=data.bytes();
        src.insert(src.end(),s.begin(),s.end());
        input.push_back(b);
    };
    for(u32 i=0;i<3;++i) put(x,a);
    put(x,e);
    for(u32 i=0;i<37;++i) {
        const auto y=noise(frameBits,rng());
        put(y,seal(y,y,Raw));
    }
    auto y=noise(8,rng());put(y,seal(y,y,Raw));
    auto b=join(input,src.size());
    require(loadLE(b,0,4)==sectorSignature);
    std::vector<Sector> groups;
    std::vector<View> frames;
    require(inspect(b,frames,&groups)==src.size() && groups.size()==4);
    require(restore(b,1)==src && restore(b,20)==src);good+=2;
    for(auto i:{0u,1u,2u,17u,65535u}) {
        auto t=b;little(t,archiveHeader,i,2);
        mustFail([&]{restore(t,3);});
    }
    for(auto s:groups) {
        const auto pos=s.raw.data()-b.data();
        for(auto i:{pos-6,pos-4,pos,pos+ptrdiff_t(s.raw.size()-1)}) {
            b[i]^=4;mustFail([&]{restore(b,4);});b[i]^=4;
        }
        mustFail([&]{restore(View(b).first(pos+s.raw.size()-1),1);});
    }
    auto p=b.begin()+(groups[1].raw.data()-b.data());
    std::swap_ranges(p,p+blockBytes,p+blockBytes);
    mustFail([&]{restore(b,4);});
    // A failed parent must also release all workers waiting on it.
    input.assign(41,e);input[0]=a;
    auto damaged=join(input,blockBytes*input.size());
    damaged[archiveHeader+15]^=8;
    for(auto n:{1u,2u,4u,20u}) mustFail([&]{restore(damaged,n);});
    mustFail([&]{restore(damaged,0);});
#endif
}
}
