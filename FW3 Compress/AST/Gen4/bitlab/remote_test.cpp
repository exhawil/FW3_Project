#include "engine.hpp"
#include "remote_set.hpp"
using namespace g4;
int main(int argc,char **argv) try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    const u32 count=argc>=2?u32(std::stoul(argv[1])):64;
    const u32 extra=argc>=3?u32(std::stoul(argv[2])):0;
    require(count && count<=2048 && extra<=4096);
    Engine e(20);
    const auto warm=noise(frameBits,624713).bytes();
    Report initial;require(restore(e.pack(warm,initial),1)==warm);
    std::printf("targets %u extra %u bytes %u\n",count,extra,(count*2+extra)*blockBytes);
    for(auto cfg:distant) {
        const auto trial=remoteTrial(count,cfg,442348,extra);
        Report st;
        const auto t=now();const auto a=e.pack(trial.bytes,st);const auto t1=now();
        const auto copy=restore(a,20);const auto t2=now();
        require(trial.bytes==copy);
        std::printf(" %u %u %zu crc=%08x raw %u exact %u\n",cfg.scale,cfg.kind,a.size(),crc32c(copy),st.plain,st.linked);
        std::printf(" rate %.1f %.1f ms %.3f %.3f\n",copy.size()*.001/(t1-t),copy.size()*.001/(t2-t1),t1-t,t2-t1);
#if defined(G4_BEYOND)
        std::printf(" paired %u tracked %u saved %llu ms %.2f %.2f %.2f\n",
            st.paired,st.foreign,st.shrink,st.query,st.local,st.foreignTime);
#endif
    }
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
