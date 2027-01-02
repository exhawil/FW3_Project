#include "engine.hpp"
#include "samples.hpp"
namespace g4 {
void probe(Engine &engine,const fs::path &path) {
    const auto length=fs::file_size(path);
    require(length>0 && length<=streamLimit);
    const auto x=load(path,0,u32(length));
    Report st;
    const double t=now();
#if defined(G4_INDEPENDENT)
    const auto b=engine.pack(x,st,0);
#else
    const auto b=engine.pack(x,st);
#endif
    const double t1=now();
    const auto y=restore(b,20);
    const double t2=now();
    require(x==y);
    std::vector<View> frames;
    std::vector<Sector> sectors;
    inspect(b,frames,&sectors);
    u32 positive=0;
    for(auto f:frames) positive+=!f.empty() && (f.size()<((loadLE(f,0,8)>>24)&0xfffff)/8);
    std::printf("%s %zu %zu crc=%08x\n",path.stem().string().c_str(),x.size(),b.size(),crc32c(b));
    std::printf(" ms %.3f %.3f rate %.2f %.2f\n",t1-t,t2-t1,x.size()*.001/(t1-t),x.size()*.001/(t2-t1));
    std::printf(" raw %u gain %u/%zu shared %u cut %llu\n",st.plain,positive,frames.size(),st.linked,st.dictionary);
    std::printf(" gpu %zu peak %zu\n",gpuUsage.live.load(),gpuUsage.peak.load());
#if defined(G4_BEYOND)
#if defined(G4_AHEAD)
    std::printf(" early %u (saved counts late only)\n",st.early);
#endif
    std::printf(" paired %u tracked %u saved %llu ms %.2f %.2f %.2f\n",
        st.paired,st.foreign,st.shrink,st.query,st.local,st.foreignTime);
#endif
#if defined(G4_PROFILE)
    std::printf(" wall %.1f %.1f %.1f %.1f %.1f\n",st.cross,st.cull,st.find,st.encode,st.finalize);
    std::printf(" cpu");
    for(auto t:st.stages) std::printf(" %.1f",t);
    std::printf("\n retry %u %u\n",st.attempts[5],st.spend[5]);
    for(u32 i=0;i<MaxMode;++i) if(st.paths[i])
        std::printf(" mode %u %u %llu\n",i,st.paths[i],st.lengths[i]);
#endif
}
}
int main(int argc,char **argv) try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    const fs::path dir=argc>1?argv[1]:"inputs";
    std::vector<fs::path> paths;
    if(argc>1 && fs::is_regular_file(dir)) {
        for(int i=1;i<argc;++i) {
            require(fs::is_regular_file(argv[i]));
            paths.emplace_back(argv[i]);
        }
    } else {
        for(const auto &f:fs::directory_iterator(dir))
            if(f.is_regular_file() && !f.is_symlink()) paths.push_back(f.path());
    }
    std::sort(paths.begin(),paths.end());
    require(!paths.empty());
    Engine engine(20);Report st;
    const auto warm=noise(frameBits,131).bytes();
    require(restore(engine.pack(warm,st),1)==warm);
    std::printf("controls=%zu\n",paths.size());
    for(auto &p:paths) probe(engine,p);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
