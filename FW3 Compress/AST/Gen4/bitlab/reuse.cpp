#include "archive.hpp"
#include "samples.hpp"
namespace g4 {
void sweep(Scout &scout,u32 g) {
    constexpr u32 n=96;
    auto x=sample(g,0,n,9,31);
    GpuTimes gpu;
    const auto ix=scout.run(x,{32,1,0},gpu);
    std::vector<Plan> plans(n);
    parallel(n,20,[&](u32 i) {makePlan(x[i],ix[i],plans[i]);});
    std::puts(groups[g].c_str());
    for(u32 mask:{0,1,2,4,8,16,15,31,63,34}) {
        u32 size[n]{};
        ScriptStats stats[n];
        const double t=now();
        parallel(n,20,[&](u32 i) {
            auto body=weave(x[i],plans[i],7,false,mask,stats+i);
            const auto e=Envelope{mask?Script:Weave,x[i].n,x[i].crc(),std::move(body)};
            require(unweave(e)==x[i]);
            auto packet=e.body.n>=x[i].n?seal(x[i],x[i],Raw):seal(x[i],e.body,e.mode);
            require(decode(packet.data)==x[i]);
            size[i]=u32(packet.data.size());
        });
        u32 total=0,used[5]{},tuned=0;
        for(u32 i=0;i<n;++i) {
            total+=size[i];tuned+=stats[i].tuned;
            for(u32 j=0;j<5;++j) used[j]+=stats[i].used[j];
        }
        std::printf("%u %u %.1f %u %u %u %u %u %u\n",mask,total,now()-t,
                    used[0],used[1],used[2],used[3],used[4],tuned);
    }
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Scout gpu(96);
    for(u32 i=0;i<4;++i) sweep(gpu,i);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
