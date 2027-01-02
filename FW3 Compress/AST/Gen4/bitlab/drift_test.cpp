#include "drift.hpp"
#include "duet.hpp"
#include "corridor.hpp"
using namespace g4;
int main() try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    constexpr u32 count=80;
    std::printf("trials %u\n",count);
    for(auto cfg:cases) {
        auto v=challengeSet(cfg,count,279017);
        std::vector<Tape> frames;
        for(auto &d:v) frames.push_back(std::move(d.data));
        std::vector<PathMap> rank(count);
        const auto t=now();findDrift(frames,rank.data());const auto dt=now()-t;
        u32 hit=0,tile=0,near=0,mid=0,far=0,good=0,noise=0,score=0,bad=0;
        u32 routes=0;
        for(u32 i=0;i<count;++i) {
            auto &r=rank[i];const auto &d=v[i];
            routes+=corridor(r,frames[i].n).count!=0;
            const auto e=std::abs(int(d.start-d.source)-int(r.initial.distance));
            hit+=e<512 && r.initial.excess>=80;
            for(u32 j=0;j<tracks;++j) {
                auto [lag,k]=r.track[j];
                if(d.distance[j]) {
                    const int diff=std::abs(int(lag)-int(d.distance[j]));
                    ++tile;
                    near+=diff<=3;mid+=diff<=6;far+=diff>32;
                    good+=k>=2000;score+=k;
                } else if(k) {++noise;bad+=k>=2000;}
            }
        }
        std::printf(" %u %u hit %u tiles %u %u %u %u ms %.2f\n",cfg.scale,cfg.kind,hit,tile,near,mid,far,dt);
        std::printf(" correct %u strength %u other %u/%u routes %u\n",good,score/std::max(1u,tile),bad,noise,routes);
    }
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
