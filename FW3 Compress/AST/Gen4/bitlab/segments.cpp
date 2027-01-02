#include "engine.hpp"
#include "samples.hpp"
namespace g4 {
void segments(Engine &engine,const Bytes &src,u32 id) {
    const auto t=now();Report stats;
    const auto a=engine.pack(src,stats);
    const auto t1=now();
    const auto back=restore(a,20);
    const auto t2=now();
    require(back==src);
    std::vector<View> parts;
    inspect(a,parts);
    std::printf("%s %zu %zu %.1f %.1f\n",groups[id].c_str(),src.size(),a.size(),t1-t,t2-t1);
    for(u32 i=0;i<parts.size();i+=256) {
        const u32 end=std::min(u32(parts.size()),i+256);
        u32 del=0,bits=0,bytes=0,orig=0,answers=0,linked=0;
        for(u32 j=i;j<end;++j) {
            const auto e=open(parts[j]);orig+=e.n;bytes+=u32(parts[j].size());
            if(e.mode!=External && e.mode!=Ledger) continue;
            ++linked;
            Reader r{e.body};r.get(1);if(r.get(4)==External) r.get(3);
            const u32 rest=r.get(20),count=r.gamma();
            if(e.mode==Ledger) readLedger(r,count);
            else for(u32 k=0;k<count;++k) {r.gamma();r.get(extBits);r.gamma();}
            bits+=r.p;
            del+=e.n-rest;answers+=count;
        }
        std::printf(" %3u %2.2f %u %u %u %u %u\n",i/16,800.*bytes/orig,bytes,bits/8,del/8,linked,answers);
    }
}
}
int main(int argc,char **argv) try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);Engine engine(20);
    const u32 n=argc>1?u32(std::stoul(argv[1])):200000000;
    for(u32 i=0;i<3;++i) segments(engine,load(file(i,0),0,n),i);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
