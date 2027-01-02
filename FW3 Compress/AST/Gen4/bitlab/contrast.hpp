#pragma once
#include "compact.hpp"
#include "samples.hpp"
#include "team.hpp"
#include <numeric>

namespace g4 {
struct Contrast {
    Team &team;
    u32 size=byteCount(frameBits),count;
    std::vector<Tape> src,body;
    std::vector<u32> best,baseline;
    explicit Contrast(Team &pool,const fs::path &path,u32 limit=32):
        team(pool),count(std::min(limit,u32(fs::file_size(path)/size))),
        src(count),body(count),best(count,size+overhead),baseline(best) {
        require(count);
        for(u32 i=0;i<count;++i) {
            const u64 pos=(fs::file_size(path)-size)*i/count;
            src[i]=Tape::read(load(path,pos,size),0,frameBits);
        }
        std::printf("%s %u\n",path.stem().string().c_str(),count*size);
    }
    static u32 predict(const Tape &x) {
        const int c=correlation(x);
        return c>=64?10:c>=12?5:12;
    }
    template<class Pack,class Read> void measure(u32 id,Pack pack,Read read,bool verbose=true) {
        const double t=now();
        team.work(count,[&](u32 i){body[i]=pack(src[i]);});
        const double t1=now();
        u32 bytes=0,better=0,gain=0;
        for(u32 i=0;i<count;++i) {
            const u32 n=byteCount(body[i].n)+overhead;
            bytes+=n;
            if(n<baseline[i]) better+=baseline[i]-n;
            if(n<best[i]) {gain+=best[i]-n;best[i]=n;}
        }
        team.work(count,[&](u32 i){
            require(read(Envelope{0,frameBits,0,std::move(body[i])})==src[i]);
        });
        if(verbose || gain) std::printf(" %u %u %u %u %.1f %.1f\n",id,bytes,better,gain,t1-t,now()-t1);
    }
    void reference() {
        measure(0,[](const Tape &x){return mesh(x,predict(x));},undoMesh);
        baseline=best;
    }
    void result() {
        const u32 start=std::accumulate(baseline.begin(),baseline.end(),0u);
        const u32 end=std::accumulate(best.begin(),best.end(),0u);
        std::printf(" total %u %u %u\n",start,end,start-end);
    }
};
template<class Run> int contrast(int argc,char **argv,Run run,u32 limit=32) try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Team team(20);
    for(int i=1;i<argc;++i) {
        Contrast c(team,argv[i],limit);
        c.reference();run(c);c.result();
    }
    std::puts("PASS");return 0;
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
}
