#include "plan.hpp"
#include "samples.hpp"
#include "parallel.hpp"
#include <memory>
int main() try {
    using namespace g4;
    constexpr u32 n=96;
    auto ix=std::make_unique<Index[]>(n);
    gpuStart(n);
    for(u32 g=0;g<4;++g) {
        auto x=sample(g,0,n,9,31);
        GpuTimes tm;
        gpuIndex(x,ix.get(),tm);
        std::vector<Plan> plan(n);
        const double t=now();
        parallel(n,20,[&](u32 i) {makePlan(x[i],ix[i],plan[i]);});
        const double ms=now()-t;
        Charges bill;
        for(u32 i=0;i<n;++i) {
            const auto before=bill.total();
            price(plan[i],bill);
            Evidence e;
            auto b=pathCode(x[i],ix[i],Memo,e);
            require(bill.total()-before+1==b.n);
        }
        std::printf("%s %.2f ms phrases=%llu steps=%llu\n",groups[g].c_str(),ms,bill.entries,bill.steps);
        std::printf(" %llu %llu %llu %llu %llu %llu\n",bill.lit,bill.edits,bill.ref,bill.run,bill.decision,bill.answer);
    }
    gpuStop();
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
