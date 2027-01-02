#include "outside.hpp"
#include "archive.hpp"
#include "samples.hpp"
#include <numeric>
namespace g4 {
void test(Across &a,u32 g) {
    const auto data=load(file(g,0),0,200000000);
    u64 total=0,bill=0,kept=0,paths=0,full=0,big=0,touched=0;
    u32 depth=0;
    double gpu=0,search=0;
    for(u32 at=0;at<data.size();at+=groupCap*blockBytes) {
        const u32 n=std::min(groupCap,framesFor(data.size()-at));
        std::vector<Tape> x(n);
        std::vector<OutsidePlan> plans(n);
        parallel(n,20,[&](u32 i) {
            auto v=View(data).subspan(at+i*blockBytes);
            x[i]=Tape::read(v,0,8*u32(std::min(v.size(),size_t(blockBytes))));
        });
        const double start=now();
        auto h=a.run(x);
        const double t=now();
        parallel(n,20,[&](u32 i) {stripPlan(x[i],std::span(x).first(i),h[i],plans[i]);});
        gpu+=t-start;search+=now()-t;
        for(u32 i=0;i<n;++i) {
            auto &p=plans[i];
            if(!p.total) continue;
            total+=p.total;bill+=p.stamp;paths+=p.path.size();++touched;
            full+=p.total==x[i].n;big+=p.total>x[i].n/4;
            for(auto &s:p.path) {
                const auto &base=plans[s.source/frameBits];
                if(base.limit<2) {kept+=s.len;p.limit=std::max(p.limit,base.limit+1);}
                p.depth=std::max(p.depth,base.depth+1);
            }
            depth=std::max(depth,p.depth);
        }
    }
    std::printf("%s bits=%llu two=%llu cost=%llu\n",groups[g].c_str(),total,kept,bill);
    std::printf(" paths=%llu hit=%llu big=%llu full=%llu depth=%u\n",paths,touched,big,full,depth);
    std::printf(" scan=%.2f plan=%.2f ms\n",gpu,search);
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Across a(groupCap);
    for(u32 i=0;i<4;++i) test(a,i);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
