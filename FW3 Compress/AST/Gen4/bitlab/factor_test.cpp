#include "archive.hpp"
#include "samples.hpp"
#include "selection.hpp"
namespace g4 {
constexpr std::array<u32,7> levels{0,96,256,512,1024,2048,4096};
struct Trial {
    u64 size=0,win=0,loss=0,kept=0;
    u32 used=0;
    double ms=0,dec=0;
};
Packet local(const Tape &x,const Hits &h,const Tape &base,const Removal &r) {
    Plan p;
    makePlan(x,h,p);
    const u32 law=chooseLaw(x,p);
    Tape b=weave(x,p,7,false,15,nullptr,law);
    u32 mode=law>=16?Blended:law?Joined:Script;
    if(byteCount(b.n)>=byteCount(x.n)) {b=x;mode=Raw;}
    if(r.tier) {
        bool ledger=false;
#if defined(G4_LEDGER)
        b=wrap(r,mode,b,&ledger);
#else
        b=wrap(r,mode,b);
#endif
        mode=ledger?Ledger:External;
    }
    return byteCount(b.n)>=byteCount(base.n)?seal(base,base,Raw):seal(base,b,mode);
}
void run(Scout &gpu,Across &far,u32 group,u32 blocks) {
    std::vector<Trial> stats(levels.size());
    double search=0;
    for(u32 block=0;block<blocks;++block) {
        const u32 n=groupCap;
        const auto bytes=load(file(group,0),block*n*blockBytes,n*blockBytes);
        std::vector<Tape> input(n);
        parallel(n,20,[&](u32 i){
            input[i]=Tape::read(View(bytes).subspan(i*blockBytes,blockBytes),0,frameBits);
        });
        const double t=now();
        auto q=far.run(input);
        std::vector<OutsidePlan> graph(n);
        parallel(n,20,[&](u32 i) {stripPlan(input[i],std::span(input).first(i),q[i],graph[i]);});
        search+=now()-t;
        std::vector<Packet> base;
        for(u32 test=0;test<levels.size();++test) {
            Trial &v=stats[test];
            const u32 minimum=levels[test];
            const double t0=now();
            std::vector<Tape> tmp(n);
            std::vector<Packet> packets(n);
            std::vector<Removal> cut(n);
            auto depth=minimum?assign(graph,minimum):std::vector<u32>(n);
            parallel(n,20,[&](u32 i) {
                if(!depth[i]) tmp[i]=input[i];
                else {
                    cut[i]=removeStrips(input[i],graph[i],depth,i,minimum);
                    tmp[i]=std::move(cut[i].rest);
                    cut[i].rest.n=tmp[i].n;
                }
            });
            GpuTimes ms;
            const auto h=gpu.run(tmp,{32,1,0},ms);
            parallel(n,20,[&](u32 i) {packets[i]=local(tmp[i],h[i],input[i],cut[i]);});
            auto joined=join(packets,bytes.size());
            const double t1=now();
            const auto x=restore(joined,20);
            v.dec+=now()-t1;
            require(x==bytes);
            v.ms+=t1-t0;v.size+=joined.size();
            if(!test) base=std::move(packets);
            else for(u32 i=0;i<n;++i) {
                const size_t a=base[i].data.size(),b=packets[i].data.size();
                if(a>b) v.win+=a-b;
                else v.loss+=b-a;
                v.used+=cut[i].tier!=0;
                v.kept+=input[i].n-tmp[i].n;
            }
        }
    }
    std::printf("%s scan=%.1f\n",groups[group].c_str(),search);
    for(u32 i=0;i<levels.size();++i) {
        auto &v=stats[i];
        std::printf("%u %llu %llu %llu %u %llu %.1f %.1f\n",levels[i],v.size,v.win,v.loss,v.used,v.kept,v.ms,v.dec);
    }
}
}
int main(int argc,char **argv) try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Scout gpu(groupCap);Across ext(groupCap);
    for(u32 g=0;g<4;++g) run(gpu,ext,g,argc>1?std::stoul(argv[1]):4);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
