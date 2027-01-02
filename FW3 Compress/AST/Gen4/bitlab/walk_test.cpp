#include "walk.hpp"
#include "guided.hpp"
#include "samples.hpp"
#include "team.hpp"
using namespace g4;
int main(int argc,char **argv) try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Team cpu(20);
    Across data(groupCap);
    std::printf("files %d\n",argc-1);
    for(int arg=1;arg<argc;++arg) {
        const fs::path p=argv[arg];
        auto raw=load(p,0,u32(fs::file_size(p)));
        data.begin(raw);
        std::vector<Horizon> ranks(data.frames);
        horizons(data,ranks);
        std::vector<Alignment> tests;
        for(u32 i=1;i<ranks.size();++i) {
            Alignment a{};u32 value=326;
            for(u32 k=0;k<probes;++k) {
                auto z=ranks[i].hit[k];
                if(z.score>value) {a={i,z.ref,originProbe(k),z.q,slope(k)};value=z.score;}
            }
            if(a.current) tests.push_back(a);
        }
        std::vector<SideMap> maps(tests.size());refine(data,tests,maps);
        struct Row {Tape x,y;Trail v;u32 old=0,ref=0;};
        std::vector<Row> rows;
        auto borrow=[&](u32 i){return Borrowed(View(raw).subspan(size_t(i)*byteCount(frameBits),byteCount(frameBits)));};
        for(u32 i=0;i<tests.size();++i) {
            const auto v=trajectory(maps[i]);
            if(v.count) {
                Row r;r.v=v;r.ref=tests[i].ref;
                r.x=Tape::read(borrow(tests[i].current).v,0,frameBits);
                r.y=Tape::read(borrow(r.ref).v,0,frameBits);
                rows.push_back(std::move(r));
            }
        }
        const u32 n=u32(rows.size());
        cpu.work(n,[&](u32 k){
            auto &r=rows[k];const auto y=borrow(r.ref);
            auto body=foreignCode(r.x,y,r.ref,1,r.v,chooseOther(r.x,y,r.v));
            std::vector<Borrowed> prev(r.ref+1,y);
            std::vector<u32> depth(r.ref+2);depth.back()=1;
            r.old=std::min(frameBits,body.n);
            require(undoForeign({Foreign,frameBits,r.x.crc(),std::move(body)},r.ref+1,prev,depth,nullptr)==r.x);
        });
        u64 old=0;for(auto &r:rows) old+=byteCount(r.old)+overhead;
        std::printf("%s frames %u prev %llu\n",p.stem().string().c_str(),n,old);
        for(u32 size:{1024,512,256,128,64,32,16,8}) {
#if defined(G4_GUIDE)
            if(size!=16) continue;
#endif
            std::vector<TiledPath> paths(n);
            std::vector<u32> cost(n),ones(n),best(n);
            u32 total=0;
            for(auto &r:rows) total+=r.v.count*1024;
            const auto t=now();
            cpu.work(n,[&](u32 k){
                auto &r=rows[k];auto &v=paths[k];
                v=traceWalk(r.x,r.y,r.v,size);best[k]=r.old;
                cost[k]=walkHeader(r.x,v,0,r.ref,1).n+r.v.count*1024-frameBits;
                u32 p=v.begin;
                for(u32 q:v.q) {
                    for(u32 j=0;j<size;j+=64)
                        ones[k]+=std::popcount((r.x.at(p+j)^r.y.at(q+j))&lo(std::min(64u,size-j)));
                    p+=size;
                }
            });
            const auto elapsed=now()-t;
            u32 one=0,header=0;for(auto a:ones) one+=a;for(auto a:cost) header+=a;
            std::printf(" w%u h%u changed %.2f%% ms %.2f\n",size,header,100.*one/std::max(1u,total),elapsed);
#if defined(G4_GUIDE)
            for(u32 id=0;id<std::size(guideRules);++id) {
#else
            for(u32 id=0;id<6;++id) {
#if defined(G4_OFFSET)
                if(id!=3) continue;
#endif
#endif
                std::vector<u32> bits(n);
                const auto t0=now();
                cpu.work(n,[&](u32 k){
                    auto &r=rows[k];
#if defined(G4_GUIDE)
                    const auto b=guidedCode(r.x,r.y,paths[k],id,r.ref,1);
                    require(r.x==restoreGuided(b,r.y,r.ref,1));
#else
                    const auto b=packWalk(r.x,r.y,paths[k],id,r.ref,1);
                    require(r.x==unpackWalk(b,r.y,r.ref,1));
#endif
                    bits[k]=std::min(frameBits,b.n);best[k]=std::min(best[k],bits[k]);
                });
                const auto t1=now();
                u64 all=0,win=0;
                for(u32 k=0;k<n;++k) {
                    all+=byteCount(bits[k])+overhead;
                    win+=byteCount(rows[k].old)-byteCount(std::min(rows[k].old,bits[k]));
                }
                std::printf("  id%u %llu save %llu ms %.2f\n",id,all,win,t1-t0);
            }
            u64 gain=0;for(u32 k=0;k<n;++k) gain+=byteCount(rows[k].old)-byteCount(best[k]);
            std::printf(" best additional %llu\n",gain);
        }
    }
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
