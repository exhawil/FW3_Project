#include "archive.hpp"
#include "samples.hpp"
namespace g4 {
void test(Scout &scout,u32 g) {
    constexpr u32 n=96,options=std::size(laws)
#if defined(G4_BLEND)
        +std::size(tiers)
#endif
        ;
    auto x=sample(g,0,n,9,31);
    GpuTimes ms;
    auto h=scout.run(x,{32,1,0},ms);
    std::vector<Plan> plans(n);
    parallel(n,20,[&](u32 i){makePlan(x[i],h[i],plans[i]);});
    std::puts(groups[g].c_str());
    u32 cost[options][n]{};
    for(u32 k=0;k<options;++k) {
        std::vector<Packet> storage(n);
        const double begin=now();
        parallel(n,20,[&](u32 i) {
            const auto b=weave(x[i],plans[i],7,false,15,nullptr,k);
            storage[i]=b.n>=x[i].n?seal(x[i],x[i],Raw):seal(x[i],b,k>=16?Blended:k?Joined:Script);
            cost[k][i]=u32(storage[i].data.size());
        });
        const double t=now();
        parallel(n,20,[&](u32 i){
            auto y=decode(storage[i].data);
            require(y==x[i] && x[i].bytes()==y.bytes());
        });
        u32 bytes=0,wins=0;
        for(u32 i=0;i<n;++i) {bytes+=cost[k][i];wins+=cost[k][i]<cost[0][i];}
        std::printf("%u %u %u %.2f %.2f\n",k,bytes,wins,t-begin,now()-t);
    }
    u32 plain=0,all=0,win=0;
    for(u32 j=0;j<n;++j) {
        u32 low=cost[0][j],full=low;
        for(u32 k=1;k<options;++k) {
            if(k<=5) low=std::min(low,cost[k][j]);
            full=std::min(full,cost[k][j]);
        }
        plain+=low;all+=full;win+=full<low;
    }
    std::printf("plain=%u full=%u wins=%u\n",plain,all,win);
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Scout gpu(96);
    for(u32 i=0;i<4;++i) test(gpu,i);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
