#include "duet.hpp"
#include "team.hpp"
#include <numeric>
using namespace g4;
struct Stats {u32 win=0,edge=0,excess=0,peak=0;};
Stats survey(const Duet &d,u32 width,u32 shift) {
    const auto &x=d.data;
    const auto mask=(1u<<width)-1;
    const u32 bins=frameBits>>shift;
    std::vector<u32> index(1u<<width,UINT32_MAX),h(bins+2);
    for(u32 i=0;i+width<=x.n;++i) {
        auto &q=index[u32(x.at(i))&mask];
        if(q==UINT32_MAX) q=i;
        else ++h[(i-q)>>shift];
    }
    u32 best=0,which=0;
    for(u32 i=1;i+1<bins;++i) {
        const auto z=h[i-1]+2*h[i]+h[i+1];
        if(z>best) {best=z;which=i;}
    }
    const u32 center=(d.start-d.source)>>shift;
    const u32 diff=which>center?which-center:center-which;
    unsigned peak=0;
    if(which) {
        for(u32 i=1;i+1<bins;++i) {
            if(i+12>=which && i<=which+12) continue;
            peak=std::max(peak,h[i-1]+2*h[i]+h[i+1]);
        }
    }
    return {diff<=2,diff<=8,best-peak,best};
}
int main() try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Team team(20);
    constexpr u32 count=20;
    std::printf("trials %u\n",count);
    for(auto cfg:cases) {
        auto v=challengeSet(cfg,count,279017);
        std::printf("set %u %u\n",cfg.scale,cfg.kind);
        for(u32 w=9;w<=19;w+=2) for(u32 k:{6u,8u}) {
            std::array<Stats,count> values;
            const double t=now();
            team.work(count,[&](u32 i){values[i]=survey(v[i],w,k);});
            Stats all;
            for(auto z:values) {
                all.win+=z.win;all.edge+=z.edge;all.excess+=z.excess;all.peak+=z.peak;
            }
            std::printf(" %u %u %u %u %u %u %.1f\n",w,k,all.win,all.edge,all.excess/count,all.peak/count,now()-t);
        }
    }
    std::puts("PASS");
} catch(...) {std::puts("FAILED");return 1;}
