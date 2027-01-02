#include "engine.hpp"
#include "samples.hpp"
#include "lags.hpp"
#include <numeric>
namespace g4 {
void dissect(u32 set) {
    const auto x=sample(set,0,96,9,31);
    std::vector<Lags> rank(x.size());
    LagTimes tm;lagRank(x,rank.data(),tm);
    std::printf("%s\n",groups[set].c_str());
    u32 i=0;
    for(auto &v:x) {
        const u32 j=i++;
        if(j%3) continue;
        std::vector<u32> table(1u<<16,~0u),dist(frameBits);
        u32 total=0,covered=0,near=0,g=0,ones=0;
        for(u32 p=0;p+127<=v.n;p+=64) {
            u64 hits=triggers(v.at(p),v.at(p+64));
            ones+=std::popcount(v.at(p));
            while(hits) {
                const u32 k=p+std::countr_zero(hits);
                const auto key=u32(v.at(k));
                auto &q=table[(key*0x9e3779b1u)>>16];
                if(q!=~0u && u32(v.at(q))==key) {
                    ++dist[k-q];g=std::gcd(g,k-q);near+=k-q<=4096;++covered;
                }
                q=k;++total;
                hits&=hits-1;
            }
        }
        auto best=std::max_element(dist.begin(),dist.end());
        const auto hi=rank[j].list;
        std::printf("%u %.2f %.2f %.2f %u %u %u | %u %u %u\n",j,ones/double(v.n),double(covered)/std::max(total,1u),
                double(near)/std::max(covered,1u),g,u32(best-dist.begin()),*best,hi[0].distance,hi[1].distance,hi[2].distance);
    }
}
}
int main() try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);lagStart(96);
    for(u32 i=0;i<3;++i) dissect(i);
    lagStop();
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
