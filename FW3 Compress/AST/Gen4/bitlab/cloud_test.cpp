#include "cloud.hpp"
#include "duet.hpp"
#include "team.hpp"
using namespace g4;
#ifndef G4_CLOUD_WIDTH
#define G4_CLOUD_WIDTH 8
#endif
int main() try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    constexpr u32 width=G4_CLOUD_WIDTH,count=20;
    Team team(20);
    std::printf("input %u width %u oracle endpoints\n",count*byteCount(frameBits),width);
    for(auto cfg:cases) {
        auto v=challengeSet(cfg,count,279017);
        std::vector<Tape> encoded(count);
        u32 best=UINT32_MAX,which=0;
        double comp=0,dec=0;
        for(u32 k=0;k<std::size(clouds);++k) {
            const auto t=now();
            team.work(count,[&](u32 i){
                const auto &d=v[i];const auto n=d.size?d.size:frameBits-d.start;
                encoded[i]=arcCode<width>(d.data,{d.source,d.start,n,k});
            });
            const auto mid=now();
            u32 size=32;
            for(auto &b:encoded) size+=byteCount(b.n)+overhead;
            team.work(count,[&](u32 i){
                require(undoArc<width>({0,frameBits,0,std::move(encoded[i])})==v[i].data);
            });
            const auto end=now();
            if(size<best) {
                best=size;which=k;
                comp=.001*count*byteCount(frameBits)/(mid-t);
                dec=.001*count*byteCount(frameBits)/(end-mid);
            }
        }
        std::printf(" %u %u id%u %u %.1f %.1f\n",cfg.scale,cfg.kind,which,best,comp,dec);
    }
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
