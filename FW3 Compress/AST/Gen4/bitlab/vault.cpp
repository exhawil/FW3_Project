#include "engine.hpp"
#include "samples.hpp"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif
namespace g4 {
void profile(Engine &engine,u32 group,const Bytes &src,u32 threshold,const fs::path &save={}) {
    Report stats;
    const double t=now();
    auto out=engine.pack(src,stats,threshold);
    const double t1=now();
    auto uncompressed=restore(out,20);
    const double t2=now();
    require(uncompressed==src);
    const double enc=t1-t,dec=t2-t1;
    if(!save.empty()) writeBytes(save,out);
    std::printf("%s %zu %zu crc=%08x\n",groups[group].c_str(),src.size(),out.size(),crc32c(out));
    std::printf(" ms %.3f %.3f rate %.2f %.2f\n",enc,dec,src.size()*.001/enc,src.size()*.001/dec);
    std::printf(" time %.1f %.1f %.1f %.1f %.1f %.1f\n",stats.read,stats.cross,stats.cull,stats.find,stats.encode,stats.finalize);
    std::printf(" levels %u %u %u raw %u removed %llu\n",stats.tiers[0],stats.tiers[1],stats.tiers[2],stats.plain,stats.dictionary);
    std::printf(" phrases %llu steps %llu\n",stats.entries,stats.edits);
}
void memory() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS p{};
    require(K32GetProcessMemoryInfo(GetCurrentProcess(),&p,sizeof(p))!=0);
    std::printf("peakWS=%zu peakCommit=%zu\n",p.PeakWorkingSetSize,p.PeakPagefileUsage);
#endif
}
}
#include "publish.hpp"
#ifdef _WIN32
int wmain(int argc,g4::Arg **argv) try {
#else
int main(int argc,g4::Arg **argv) try {
#endif
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    if(argc<2 || fs::path(argv[1])=="--help") {
        std::puts("vault bench [bytes] [id] [minbits] [save] [first] [count]\nvault pack <input> <output>");
        return 0;
    }
    const auto cmd=fs::path(argv[1]).string();
    const double t=now();
    Engine engine(20);
    if(cmd=="pack" && argc==4) {
        const fs::path input=argv[2],output=argv[3];
        require(fs::is_regular_file(input) && !fs::exists(output));
        require(fs::file_size(input)<=streamLimit);
        const auto x=load(input,0,u32(fs::file_size(input)));
        Report stats;
        const auto b=engine.pack(x,stats);
        require(restore(b,20)==x);
        publish(output,b);
        std::printf("%zu -> %zu\n",x.size(),b.size());
        return 0;
    }
    if(cmd!="bench") throw std::runtime_error("expected bench or pack");
    const auto arg=[&](int i,u32 def){return argc>i?u32(std::stoul(argv[i])):def;};
    const u32 length=arg(2,200000000),id=arg(3,0),minimum=arg(4,96);
    const u32 save=arg(5,0),first=arg(6,0),count=arg(7,4);
    require(first<5 && count<=5-first && length<=streamLimit);
    Report tmp;
    const auto warm=noise(frameBits,17).bytes();
    require(restore(engine.pack(warm,tmp),1)==warm);
    std::printf("workers=20 init=%.2f min=%u\n",now()-t,minimum);
    for(u32 i=first;i<first+count;++i) {
        const auto src=load(file(i,id),0,length);
        profile(engine,i,src,minimum,save?"group"+std::to_string(i)+".g4b":"");
    }
    memory();
    std::printf("gpuBytes=%zu peak=%zu\n",gpuUsage.live.load(),gpuUsage.peak.load());
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
