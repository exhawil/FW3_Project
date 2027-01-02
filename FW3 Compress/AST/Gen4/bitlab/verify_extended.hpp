#pragma once
#include "holes.hpp"
#include "population.hpp"
namespace g4 {
void checkPacked(const Tape &x,Tape b,u32 mode) {
    require(b.n>1 && b.n<x.n);
    const auto packet=seal(x,b,mode);
    require(decode(packet.data)==x);
    ++good;
    // Exercise the parser even if the outer checksum is valid.
    auto truncated=b;truncated.n--;
    truncated.w[truncated.n>>6]&=lo(truncated.n&63);
    mustFail([&] {decode(seal(x,truncated,mode).data);});
    std::mt19937 rng(mode);
    for(u32 i=0;i<64;++i) {
        const auto k=rng()%b.n;
        b.w[k>>6]^=1ull<<(k&63);
        try {
            const auto y=decode(seal(x,b,mode).data);
            if(!(x==y)) throw std::logic_error("accepted altered plaintext");
            ++good;
        } catch(const std::runtime_error &) {++rejected;}
        b.w[k>>6]^=1ull<<(k&63);
    }
}
void verifyTurns() {
    std::mt19937 rng(4403);
    for(u32 w=2;w<=64;++w) for(u32 p=0;p<w;++p) {
        for(u32 n:{p,p+w-1,p+w,p+2*w+1,211u+u32(rng()%500)}) {
            const auto a=noise(n,rng());
            const auto b=mirror(a,{w,p});
            require(mirror(b,{w,p})==a);
            for(u32 i=0;i<a.n;++i) {
                u32 j=i;
                if(i>=p) {
                    const u32 k=(i-p)%w,start=i-k;
                    if(start+w<=a.n) j=start+w-1-k;
                }
                require(!((b.at(i)^a.at(j))&1));
            }
            ++good;
        }
    }
    constexpr u32 lengths[]={0,1,2,7,13,31,63,64,65,127,128,255,256,257,2607,8191,8193,65537,frameBits-1,frameBits};
    for(auto n:lengths) {
        const auto x=noise(n,rng());
        for(u32 i=0;i<std::size(compactRules);++i) {
            require(undoMesh({Mesh,n,0,mesh(x,i)})==x);
            auto m=Mirror{2+rng()%63,0};m.offset=std::min(n,u32(rng()%m.width));
            require(undoMirrorMesh({Mirrored,n,0,mirrorMesh(x,m,i)})==x);
            good+=2;
        }
        for(u32 j=0;j<4;++j) {
            const Puncture p{rng()%7,rng()%3,rng()%16,j};
            require(unpuncture({0,n,0,puncture(x,p)})==x);
            u32 omitted=0;
            const Mass pop{3+rng()%7,rng()%32,j};
            require(undoPopulation({0,n,0,population(x,pop,omitted)})==x);
            good+=2;
        }
    }
    for(u32 w=2;w<=32;++w) for(u32 p=0;p<w;++p) {
        for(u32 k=0;k<3;++k) for(u32 lag=1;lag<=4;++lag) {
            const Lift a{w,p,lag,k};
            const u32 n=a.prefix()+rng()%(8*w+1);
            const auto x=noise(n,rng());
            const auto b=encodeLift(x,a);
            require(undoLift({Lifted,n,0,b})==x);++good;
        }
    }
    for(u32 w:{2u,5u,11u,16u,23u,31u,32u}) {
        const auto x=noise(frameBits,rng());
        for(u32 k=0;k<3;++k) {
            const auto b=encodeLift(x,{w,w-1,4,k});
            require(undoLift({Lifted,x.n,0,b})==x);++good;
        }
    }
    const auto x=repeats(61,15613,555);
    checkPacked(x,mesh(x,4),Mesh);
    checkPacked(x,mirrorMesh(x,{13,3},1),Mirrored);
    const auto y=repeats(32,20371,rng());
    checkPacked(y,encodeLift(y,{32,7,4,2}),Lifted);
    u32 mode=0;
    Plan plan;
    plan.phrases.push_back({61,61,x.n-61,0});
    auto body=patchMesh(x,plan,6,mode);require(mode==PatchMesh);
    checkPacked(x,std::move(body),mode);
}
void verifyWide() {
    const u32 idx=groupCap-1;
    const auto value=noise(frameBits,5632).bytes();
    std::vector<Borrowed> sources(idx,Borrowed(value));
    std::vector<u32> levels(groupCap,0);levels.back()=1;
    for(u32 ref:{0u,1u,idx/2,idx/2+1,idx-1}) {
        const Address from=Address(ref)*frameBits;
        Tape target(frameBits);
        Removal cut;cut.tier=1;
        for(u32 i=0;i<80;++i) {
            const u32 pos=i==79?frameBits-311:1203*i+(i&1);
            target.put(i,5);cut.rest.put(i,5);
            cut.pieces.push_back({target.n,from+pos,311});
            target.append(sources[ref],pos,311);
        }
        for(bool ledger:{false,true}) {
            bool used=false;
            auto body=wrap(cut,Raw,cut.rest,ledger?&used:nullptr);
            require(used==ledger);
            const auto p=seal(target,body,used?Ledger:External);
            auto e=open(p.data);
            require(uncut(e,idx,std::span(sources),levels)==target);++good;
            auto off=levels;off[ref]=1;
            mustFail([&]{uncut(e,idx,std::span(sources),off);});
            mustFail([&]{uncut(e,idx,std::span(sources).first(ref),levels);});
        }
        cut.pieces.back().source=from+frameBits-310;
        auto malformed=wrap(cut,Raw,cut.rest);
        auto e=open(seal(target,malformed,External).data);
        mustFail([&]{uncut(e,idx,std::span(sources),levels);});
    }
}
}
