#include "population.hpp"
#include "team.hpp"
#include "samples.hpp"
#include <numeric>
namespace g4 {
void evaluate(Team &team,const fs::path &path) {
    const u32 size=byteCount(frameBits);
    const u32 count=std::min(32u,u32(fs::file_size(path)/size));
    require(count);
    std::vector<Tape> src(count),body(count);
    for(u32 i=0;i<count;++i) {
        const u64 pos=(fs::file_size(path)-size)*i/count;
        src[i]=Tape::read(load(path,pos,size),0,frameBits);
    }
    std::vector<u32> best(count,size+overhead),removed(count);
    std::printf("%s %u\n",path.stem().string().c_str(),count*size);
    for(u32 ctx:{0u,1u,2u,3u}) for(u32 d:{0u,1u,3u,13u}) {
        if(ctx && d) continue;
        for(u32 log=3;log<=9;++log) {
            const double t=now();
            team.work(count,[&](u32 i){body[i]=population(src[i],{log,d,ctx},removed[i]);});
            const double t1=now();
            u32 bytes=0,deleted=0,gain=0;
            for(u32 i=0;i<count;++i) {
                const u32 n=byteCount(body[i].n)+overhead;
                bytes+=n;deleted+=removed[i];
                if(n<best[i]) {gain+=best[i]-n;best[i]=n;}
            }
            team.work(count,[&](u32 i){
                require(undoPopulation(Envelope{0,frameBits,0,std::move(body[i])})==src[i]);
            });
            std::printf(" %u %u %u %u %u %u %.1f %.1f\n",ctx,d,log,bytes,deleted,gain,t1-t,now()-t1);
        }
    }
    std::printf(" best %u\n",std::accumulate(best.begin(),best.end(),0u));
}
}
int main(int argc,char **argv) try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Team team(20);
    for(int i=1;i<argc;++i) evaluate(team,argv[i]);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
