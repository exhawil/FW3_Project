#include "engine.hpp"
#include "samples.hpp"
using namespace g4;
struct TrialRule {u32 mean,bias,pairs,range;};
constexpr TrialRule tests[]={{7,0,50,2},{11,0,80,3},{17,0,100,4},{23,0,40,3},
                        {13,3,60,2},{13,10,60,2},{13,25,60,2},{13,50,60,2}};
Bytes shiftedSource(u32 id,const TrialRule &r) {
    std::mt19937_64 rng(53469ull+id*37117);
    const auto original=noise(frameBits,rng());
    Tape y(frameBits);
    const u32 start=frameBits/2+u32(rng()%119927);
    const u32 source=u32(rng()%89713);
    const u32 end=frameBits-u32(rng()%27701);
    y.append(original,0,start);
    u32 q=source;
    while(y.n<end && q+128<start) {
        const u32 same=std::min({1+u32(rng()%(2*r.mean-1)),end-y.n,start-q});
        y.append(original,q,same);q+=same;
        u32 a=1+u32(rng()%r.range),b=1+u32(rng()%r.range);
        if(rng()%100>=r.pairs) {if(rng()&1) a=0;else b=0;}
        if(rng()%100<r.bias) ++a;
        y.put(rng(),std::min(b,end-y.n));
        q+=a;
    }
    y.append(original,y.n,frameBits-y.n);
    return y.bytes();
}
int main() try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Engine engine(20);
    constexpr u32 count=120;
    const auto priming=noise(frameBits,817).bytes();
    Report dummy;require(restore(engine.pack(priming,dummy),1)==priming);
    std::printf("input %u\n",count*blockBytes);
    for(auto r:tests) {
        Bytes x;
        for(u32 i=0;i<count;++i) {
            auto block=shiftedSource(i,r);
            x.insert(x.end(),block.begin(),block.end());
        }
        Report st;const auto t=now();
        const auto b=engine.pack(x,st);
        const auto mid=now();
        const auto copy=restore(b,20);
        const auto end=now();
        require(copy==x);
        std::printf(" mean %u bias %u size %zu raw %u crc=%08x\n",r.mean,r.bias,b.size(),st.plain,crc32c(x));
        std::printf(" rate %.1f %.1f",.001*x.size()/(mid-t),.001*x.size()/(end-mid));
#if defined(G4_PROFILE)
        std::printf(" tracked %u mask %u",st.paths[Tracked],st.paths[Masked]);
#endif
        std::puts("");
    }
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
