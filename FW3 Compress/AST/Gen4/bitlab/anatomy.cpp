#include "engine.hpp"
#include "samples.hpp"
namespace g4 {
struct Costs {
    u64 total=0,body=0,raw=0,offsets=0,count=0,anchors=0,near=0,zero=0,dual=0,flips=0,same=0,literal=0,added=0,del=0;
    u64 transmitted=0;
    void measure(View b) {
        const auto e=open(b);
        total+=b.size();
        if(e.mode!=External && e.mode!=Ledger) {
            body+=e.body.n;
            if(e.mode==Raw) raw+=e.n;
            return;
        }
        ++count;
        Reader r{e.body};
        r.get(1);
        const auto tag=r.get(4);
        const auto mode=tag==External?16+r.get(3):tag,n=r.get(20),k=r.gamma();
        if(mode==Raw) raw+=n;
        std::vector<Strip> path;
        if(e.mode==Ledger) path=readLedger(r,k);
        else {
            u32 end=0;
            for(u32 i=0;i<k;++i) {
                const u32 p=end+r.gamma()-1,q=r.get(extBits),len=95+r.gamma();
                path.push_back({p,q,len});end=p+len;
            }
        }
        body+=e.body.n-r.p;offsets+=r.p;anchors+=path.size();
        transmitted+=e.n-n;
        int64_t last=0;
        int sign=0;
        for(auto &s:path) {
            const auto d=int64_t(s.source)-s.pos;
            auto delta=d-last;
            if(!delta) ++zero;
            if(std::abs(delta)<128) ++near;
            const auto dir=int(delta>0)-int(delta<0);
            flips+=dir*sign<0;
            if(dir) sign=dir;
            last=d;
        }
    }
};
void diagnostic(Engine &engine,const Bytes &src,u32 id) {
    std::printf("%s %zu\n",groups[id].c_str(),src.size());
    std::vector<u32> low;
    for(u32 limit:{0,96,192,384,768,1536,3072,6144,12288,24576,49152}) {
        Report stats;
        const double t=now();
        const auto a=engine.pack(src,stats,limit);
        const double t1=now();
        require(restore(a,20)==src);
        std::vector<View> parts;
        inspect(a,parts);
        Costs c;
        u64 optimum=0;
        if(low.empty()) low.resize(parts.size(),~0u);
        for(u32 i=0;i<parts.size();++i) {
            c.measure(parts[i]);
            low[i]=std::min(low[i],u32(parts[i].size()));
            optimum+=low[i];
        }
        require(c.total+archiveHeader==a.size());
        std::printf("%u %zu %llu %llu %llu %llu %.1f\n",limit,a.size(),c.offsets/8,c.body/8,c.transmitted/8,optimum+archiveHeader,t1-t);
        std::printf(" anchors %llu identical %llu near %llu flips %llu\n",c.anchors,c.zero,c.near,c.flips);
    }
}
}
int main(int argc,char **argv) try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Engine engine(20);
    const u32 n=argc>1?u32(std::stoul(argv[1])):200000000;
    const u32 count=argc>2?u32(std::stoul(argv[2])):2;
    require(count<=4);
    for(u32 i=0;i<count;++i) diagnostic(engine,load(file(i,0),0,n),i);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
