#include "corridor.hpp"
#include "duet.hpp"
#include "team.hpp"
using namespace g4;
#ifndef G4_CLOUD_WIDTH
#define G4_CLOUD_WIDTH 8
#endif
int main() try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    constexpr u32 width=G4_CLOUD_WIDTH,count=80;
    Team team(20);
    std::printf("input %u width %u\n",count*byteCount(frameBits),width);
    for(auto cfg:cases) {
        auto v=challengeSet(cfg,count,279017);
        std::vector<Tape> src,encoded(count);
        std::vector<Corridor> route(count);
        std::vector<PathMap> m(count);
        for(auto &d:v) src.push_back(std::move(d.data));
        const auto start=now();
        findDrift(src,m.data());
        u32 hit=0,mean=0,change=0;
        for(u32 i=0;i<count;++i) {
            auto &r=route[i];r=corridor(m[i],src[i].n);
            if(r.count) {++hit;mean+=r.strength;change+=r.change;}
        }
        const auto find=now()-start;
        u32 best=UINT32_MAX,id=0;
        double e=0,r=0;
        std::printf("set %u %u %u %u %u %.1f\n",cfg.scale,cfg.kind,hit,mean/std::max(1u,hit),change/std::max(1u,hit),find);
        if(!hit) continue;
        for(u32 k=0;k<std::size(clouds);++k) {
            const auto t=now();
            team.work(count,[&](u32 i){
                if(route[i].count) encoded[i]=routeCode<width>(src[i],route[i],k);
            });
            const auto mid=now();
            u32 size=32;
            for(u32 i=0;i<count;++i) size+=overhead+
                (route[i].count?std::min(byteCount(encoded[i].n),byteCount(frameBits)):byteCount(frameBits));
            team.work(count,[&](u32 i){
                if(route[i].count) require(undoRoute<width>({0,frameBits,0,std::move(encoded[i])})==src[i]);
            });
            const auto end=now();
            if(size<best) {best=size;id=k;e=mid-t;r=end-mid;}
            std::printf(" %u %u %.2f %.2f\n",k,size,mid-t,end-mid);
        }
        std::printf(" best %u %u %.2f %.2f\n",id,best,e,r);
    }
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
