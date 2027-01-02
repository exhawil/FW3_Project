#include "bridge.hpp"
#include "choose.hpp"
#include "parallel.hpp"
#include "samples.hpp"
#include <memory>

namespace g4 {
constexpr u32 cap=96;
struct Case {
    u32 bytes[7]{},depth=0;
};
void one(const Tape &x,const Index &ix,const Lags &r,Case &v) {
    for(auto c:r.list) require(std::abs(c.gain-checkLag(x,c.distance))<0.05);
    const auto chosen=choose(x,r);
    v.depth=chosen.key.size;
    Key near;
    for(u32 j=1;j<=chosen.key.size;++j) near.add(j);
    const u32 raw=byteCount(x.n)+overhead;
    v.bytes[0]=raw;
    for(u32 m:{Exact,Delta,Bridge}) {
        Trace tr;
        auto a=links(x,ix,m,tr);
        require(decode(a.data)==x);
        v.bytes[0]=std::min(v.bytes[0],u32(a.data.size()));
    }
    DictFit f;
    auto measure=[&](Key k,Book book) {
        train(x,k,book,f);
        const auto body=encodeDict(x,f);
        if(body.n>=x.n) return raw;
        auto p=seal(x,body,Predict);
        const auto out=decode(p.data);
        require(out==x && out.bytes()==x.bytes());
        return u32(p.data.size());
    };
    v.bytes[1]=measure(near,Stored);
    v.bytes[2]=measure(chosen.key,Stored);
    v.bytes[3]=measure(chosen.key,Online);
    v.bytes[4]=measure({},Rebuilt);
    v.bytes[5]=measure(chosen.full,Online);
    v.bytes[6]=*std::min_element(v.bytes,v.bytes+6);
}
void run(u32 g) {
    auto x=sample(g,0,cap,9,31);
    auto ix=std::make_unique<Index[]>(cap);
    Lags ranks[cap];Case values[cap]{};
    LagTimes t;GpuTimes s;
    gpuIndex(x,ix.get(),s);
    const double start=now();
    lagRank(x,ranks,t);
    const double search=now()-start;
    parallel(cap,20,[&](u32 i) {one(x[i],ix[i],ranks[i],values[i]);});
    u32 sum[7]{},counts[6]{},depth=0;
    for(const auto &v:values) {
        for(u32 j=0;j<7;++j) sum[j]+=v.bytes[j];
        ++counts[std::min_element(v.bytes,v.bytes+6)-v.bytes];
        depth+=v.depth;
    }
    std::printf("%s scan=%.3f ms total=%.1f k=%.1f\n",groups[g].c_str(),search,now()-start,double(depth)/cap);
    for(auto a:sum) std::printf(" %u",a);
    std::puts("");
    for(auto a:counts) std::printf(" %u",a);
    std::puts("");
}
}
int main() try {
    using namespace g4;
    gpuStart(cap);lagStart(cap);
    for(u32 i=0;i<4;++i) run(i);
    lagStop();gpuStop();
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
