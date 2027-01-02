#include "engine.hpp"
#include "samples.hpp"
namespace g4 {
void compare(Engine &engine,View src,u32 id) {
    std::vector<View> frames;
    std::vector<u32> best;
    std::printf("%s %zu\n",groups[id].c_str(),src.size());
    for(const auto policy:{MatchOnly,Monotone,Separate,Joint}) {
        Report r;r.policy=policy;
        const auto a=engine.pack(src,r);
        require(restore(a,20)==Bytes(src.begin(),src.end()));
        inspect(a,frames);
        if(best.empty()) best.resize(frames.size(),~0u);
        u64 total=frames.size()==1?0:archiveHeader;
        for(u32 i=0;i<frames.size();++i) {
            best[i]=std::min(best[i],u32(frames[i].size()));
            total+=best[i];
        }
        require(policy!=Monotone || !r.signs);
        require(policy!=Separate || !r.adjust);
        require(policy!=MatchOnly || !(r.changes || r.exchange || r.signs));
        std::printf(" %u %zu %llu crc=%08x\n",u32(policy),a.size(),total,crc32c(a));
        std::printf(" mixed %llu signs %llu net0 %llu\n",r.changes,r.signs,r.spent);
        std::printf(" same-step %llu unequal %llu\n",r.exchange,r.adjust);
        std::printf(" implicit %u/%u saved %llu\n",r.echoes,r.attempts,r.saved);
    }
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    Engine engine(20);
    for(u32 i=0;i<5;++i) compare(engine,load(file(i,0),0,i==4?211947520:200000000),i);
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
