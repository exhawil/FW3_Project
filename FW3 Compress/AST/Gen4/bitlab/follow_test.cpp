#include "corridor.hpp"
#include "duet.hpp"
#include "team.hpp"
using namespace g4;
int main() try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    constexpr u32 count=80;
    Team team(20);
    std::printf("input %u\n",count*byteCount(frameBits));
    u32 verified=0;
    for(auto cfg:cases) {
        auto v=challengeSet(cfg,count,279017);
        std::vector<Tape> src,encoded(count);
        std::vector<Corridor> path(count);
        std::vector<u32> rules(count);
        std::vector<PathMap> m(count);
        for(auto &d:v) src.push_back(std::move(d.data));
        const auto start=now();
        findDrift(src,m.data());
        const auto find=now();
        team.work(count,[&](u32 i) {
            path[i]=corridor(m[i],src[i].n);
            if(path[i].count) rules[i]=learnRoute(src[i],path[i]);
        });
        const auto learn=now();
        team.work(count,[&](u32 i) {
            if(path[i].count) encoded[i]=routeCode<16>(src[i],path[i],rules[i]);
        });
        const auto mid=now();
        u32 bytes=32,wins=0;
        for(auto &b:encoded) {
            const bool use=b.n && b.n<frameBits;
            wins+=use;bytes+=(use?byteCount(b.n):byteCount(frameBits))+overhead;
        }
        team.work(count,[&](u32 i) {
            if(path[i].count) require(undoRoute<16>({0,frameBits,0,encoded[i]})==src[i]);
        });
        const auto end=now();
        team.work(count,[&](u32 i) {
            if(!path[i].count) return;
            const auto ref=routeCode<16,false>(src[i],path[i],rules[i]);
            require(ref==encoded[i] && undoRoute<16,false>({0,frameBits,0,ref})==src[i]);
        });
        for(auto &p:path) verified+=p.count!=0;
        std::printf(" %u %u %u %u %.1f %.1f %.1f %.1f\n",cfg.scale,cfg.kind,wins,bytes,find-start,learn-find,mid-learn,end-mid);
    }
    std::printf("same scalar/vector streams %u\n",verified);
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
