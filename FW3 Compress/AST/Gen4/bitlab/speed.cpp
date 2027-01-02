#include "runtime.hpp"
#include <cstdlib>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif
namespace g4 {
void bench(Runtime &runtime,u32 group,u32 bytes,u32 id,bool save) {
    const Bytes x=load(file(group,id),0,bytes);
    Metrics m;
    const double start=now();
    const auto b=runtime.pack(x,m);
    const double t=now();
    const auto out=restore(b,runtime.workers);
    const double t2=now();
    m.encode=t-start;m.expand=t2-t;
    require(x==out);
    if(save) writeBytes("group"+std::to_string(group)+".g4b",b);
    std::printf("%s %zu %zu raw=%u crc=%08x\n",groups[group].c_str(),x.size(),b.size(),m.raw,crc32c(b));
    std::printf(" E %.3f D %.3f ms %.2f %.2f MB/s\n",m.encode,m.expand,
                x.size()/1000./m.encode,x.size()/1000./m.expand);
    std::printf(" P %.2f I %.2f M %.2f C %.2f J %.2f\n",m.prep,m.find,m.parse,m.code,m.joinTime);
    std::printf(" GPU %.2f %.2f %.2f\n",m.gpu.upload,m.gpu.search,m.gpu.download);
    for(u32 i=0;i<32;++i) if(m.rules[i]) std::printf(" r%u=%u",i,m.rules[i]);
    std::puts("");
}
void peak() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS p{};
    require(K32GetProcessMemoryInfo(GetCurrentProcess(),&p,sizeof(p))!=0);
    std::printf("peakWS=%zu peakCommit=%zu\n",p.PeakWorkingSetSize,p.PeakPagefileUsage);
#endif
}
}
int main(int argc,char **argv) try {
    using namespace g4;
    const auto arg=[&](int i,u32 def){return argc>i?u32(std::stoul(argv[i])):def;};
    const u32 threads=arg(1,20),bytes=arg(2,1u<<25),id=arg(3,0),save=arg(4,0),sets=arg(5,4);
    require(threads>=1 && threads<=64 && sets<=5 && bytes<=200000000);
    std::setvbuf(stdout,nullptr,_IONBF,0);
    const double start=now();
    Runtime runtime(128,threads);
    Metrics w;
    const Bytes sample=noise(frameBits,17).bytes();
    require(restore(runtime.pack(sample,w),threads)==sample);
    std::printf("threads=%u initWarm=%.2f ms\n",threads,now()-start);
    for(u32 i=0;i<sets;++i) bench(runtime,i,bytes,id,save!=0);
    peak();std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
