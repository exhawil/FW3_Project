#include "bridge.hpp"
#include "samples.hpp"
#include "parallel.hpp"
#include <memory>
namespace g4 {
constexpr u32 batch=96;
struct Sizes {u64 bytes[9]{};double encode[8]{},restore[8]{};};
void measure(u32 g) {
    auto x=sample(g,0,batch,9,31);
    auto ix=std::make_unique<Index[]>(batch);
    GpuTimes gpu;
    gpuIndex(x,ix.get(),gpu);
    Sizes size[batch]{};
    std::vector<Plan> plans(batch);
    const double start=now();
    parallel(batch,20,[&](u32 i) {makePlan(x[i],ix[i],plans[i]);});
    const double parse=now()-start;
    parallel(batch,20,[&](u32 i) {
        const auto &src=x[i];
        Evidence e;
        auto &v=size[i];
        v.bytes[8]=overhead+byteCount(std::min(src.n,pathCode(src,ix[i],Memo,e).n));
        for(u32 j=0;j<8;++j) {
            const double e0=now();
            const auto b=weave(src,plans[i],j);
            const auto p=b.n>=src.n?seal(src,src,Raw):seal(src,b,Weave);
            const double d0=now();
            const auto restored=decode(p.data);
            v.restore[j]=now()-d0;
            v.encode[j]=d0-e0;
            require(restored==src && restored.bytes()==src.bytes());
            v.bytes[j]=p.data.size();
        }
    });
    u64 sum[9]{},best=0;
    double enc=0,dec=0;
    for(auto &v:size) {
        for(u32 j=0;j<9;++j) sum[j]+=v.bytes[j];
        best+=*std::min_element(v.bytes,v.bytes+9);
        enc+=v.encode[7];dec+=v.restore[7];
    }
    std::printf("%s old=%llu best=%llu\n",groups[g].c_str(),sum[8],best);
    for(u32 j=0;j<8;++j) std::printf(" %llu",sum[j]);
    std::printf("\n scan=%.2f parse=%.2f sumE=%.1f sumD=%.1f\n",
                gpu.upload+gpu.search+gpu.download,parse,enc,dec);
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    gpuStart(batch);
    for(u32 i=0;i<4;++i) measure(i);
    gpuStop();std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
