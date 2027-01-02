#include "engine.hpp"
#include "duet.hpp"
using namespace g4;
int main() try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Engine engine(20);
    Report warm;
    const auto priming=noise(frameBits,6485).bytes();
    require(restore(engine.pack(priming,warm),1)==priming);
    constexpr u32 count=80;
    std::printf("input %u\n",count*blockBytes);
    for(auto c:cases) {
        const auto examples=challengeSet(c,count,279017);
        Bytes x;u32 add=0,del=0,joint=0;
        for(auto &d:examples) {
            const auto b=d.data.bytes();x.insert(x.end(),b.begin(),b.end());
            add+=d.inserted;del+=d.dropped;joint+=d.joint;
        }
        Report st;const auto t=now();
        const auto b=engine.pack(x,st);
        const auto mid=now();
        const auto copy=restore(b,20);
        const auto end=now();
        require(copy==x);
        std::printf(" %u %u %zu %u %u %u\n",c.scale,c.kind,b.size(),add,del,joint);
        std::printf(" rate %.1f %.1f steps %llu raw %u\n",.001*x.size()/(mid-t),.001*x.size()/(end-mid),st.edits,st.plain);
#if defined(G4_PROFILE)
        std::printf(" tracked %u masked %u find %.1f encode %.1f\n",st.paths[Tracked],st.paths[Masked],st.find,st.encode);
#endif
    }
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
