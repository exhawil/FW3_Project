#include "stencil.hpp"
#include "duet.hpp"
using namespace g4;
int main() try {
    std::setvbuf(stdout,nullptr,_IONBF,0);
    const auto v=challengeSet({4,4},80,279017);
    u32 good=0;
    for(auto &d:v) {
        Corridor c;
        c.first=(d.start+1023)>>10;c.count=(d.size/1024)-1;
        c.lag.fill(d.start-d.source);
        const auto s=discoverStencil(d.data,c);require(s.valid(frameBits));
        auto body=applyStencil(d.data,s);
        if(!good) std::printf("p%u d%u w%u n%u key%llx bit%u\n",s.p,s.d,s.w,s.n,s.known,body.n);
        const auto y=undoStencil({0,frameBits,0,body});
        if(!(d.data==y)) {
            for(u32 k=0;k<d.data.n;++k) if((y.at(k)^d.data.at(k))&1) {
                std::printf("mismatch %u case %u width %u start %u\n",k,good,s.w,s.p);
                throw std::runtime_error("mismatch");
            }
        }
        ++good;
    }
    std::printf("direct %u\nPASS\n",good);
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
