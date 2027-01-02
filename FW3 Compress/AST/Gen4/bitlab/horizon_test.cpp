#include "horizon.hpp"
#include "remote_set.hpp"
using namespace g4;
int main(int argc,char **argv) try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    const u32 count=argc>=2?u32(std::stoul(argv[1])):64;
    const u32 extra=argc>=3?u32(std::stoul(argv[2])):0;
    require(count && count<=2048 && extra<=4096);
    Across data(groupCap);
    std::printf("targets %u extra %u\n",count,extra);
    for(auto cfg:distant) {
        const auto trial=remoteTrial(count,cfg,442348,extra);
        data.begin(trial.bytes);data.batch(0,1);
        std::vector<Horizon> rank(2*count+extra);
        const auto t=now();horizons(data,rank);const auto elapsed=now()-t;
        u32 correct=0,any=0,two=0,weak=UINT32_MAX,best=0,total=0,top=0,lucky=0;
        for(u32 f=0;f<rank.size();++f) {
            const auto &r=rank[f];
            const bool target=f>=count+extra && cfg.scale;
            u32 wins=0,high=0;
            for(u32 j=0;j<probes;++j) {
                const auto [ref,q,z]=r.hit[j];
                const u32 center=originProbe(j);
                if(!f) {require(!z);continue;}
                require(!z || (ref<f && q<frameBits));
                bool equal=false;
                if(target) {
                    const auto &p=trial.pairs[f-count-extra];
                    const u32 expected=p.position[center/1024];
                    if(expected && center>=p.b+32768 && center+32768<=p.end) ++total;
                    equal=expected && ref==p.ref && std::abs(int(expected)-int(q))<=256;
                }
                if(equal) {
                    ++wins;high=std::max(high,z);
                } else {
                    best=std::max(best,z);lucky+=z>336;
                    if(!target) top=std::max(top,z);
                }
            }
            if(target) {
                correct+=wins;any+=wins>=1;two+=wins>=2;
                weak=std::min(weak,high);
            }
        }
        std::printf(" %u %u full %u ok %u any %u two %u ms %.2f\n",cfg.scale,cfg.kind,total,correct,any,two,elapsed);
        std::printf(" min %u false %u noise %u above %u\n",weak==UINT32_MAX?0:weak,best,top,lucky);
    }
    std::puts("PASS");
} catch(const std::exception &e){std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
