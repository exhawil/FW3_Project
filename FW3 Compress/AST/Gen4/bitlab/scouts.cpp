#include "archive.hpp"
#include "samples.hpp"
#include <cstdio>
namespace g4 {
constexpr u32 count=96;
void sweep(Scout &gpu,u32 set) {
    auto x=sample(set,0,count,9,31);
    std::puts(groups[set].c_str());
    for(auto p:{Policy{32,4,0},Policy{32,2,0},Policy{32,1,0},Policy{28,2,0},Policy{26,1,0},
                Policy{24,1,0},Policy{26,2,4},Policy{26,2,9},Policy{26,2,17},Policy{24,1,6}}) {
        GpuTimes ms;
        const double t=now();
        const auto hits=gpu.run(x,p,ms);
        const double t1=now();
        std::vector<Packet> frames(count);
        std::vector<Plan> plan(count);
        parallel(count,20,[&](u32 i){makePlan(x[i],hits[i],plan[i]);});
        const double t2=now();
        parallel(count,20,[&](u32 i) {
            auto body=weave(x[i],plan[i],7,true);
            frames[i]=byteCount(body.n)<byteCount(x[i].n)?seal(x[i],body,ScoutWeave):seal(x[i],x[i],Raw);
        });
        const double t3=now();
        parallel(count,20,[&](u32 i) {require(decode(frames[i].data)==x[i]);});
        const double t4=now();
        u64 sum=0,shorter=0;
        for(u32 i=0;i<count;++i) {
            sum+=frames[i].data.size();
            for(auto &q:plan[i].phrases) shorter+=q.distance && q.length<32;
        }
        std::printf("%u.%u.%u %llu %llu %.2f %.2f %.2f %.2f %.2f\n",p.width,p.level,p.hole,
                    sum,shorter,t1-t,t2-t1,t3-t2,t4-t3,ms.download);
    }
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Scout gpu(count);
    for(u32 i=0;i<4;++i) sweep(gpu,i);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
