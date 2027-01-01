#include "avx_support.hpp"
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <thread>
#include <vector>

std::uint64_t hashProbe(const void*,size_t,std::uint64_t,unsigned) noexcept;
int main(int argc,char**) {
    if(!fw3::ast::engine::detail::supportsSequenceISA())return 77;
    constexpr unsigned modes[]={0,1024,2048,4096};
    constexpr size_t mib=1u<<20;
    std::mt19937 rng(251);
    std::vector<unsigned char> input((argc==1?160:9)*mib+4096);
    for(auto& b:input)b=static_cast<unsigned char>(rng());
    size_t checked=0;
    for(int base:{65536,131072,1048576,8388608})for(int i=-32;i<96;++i) {
        const auto* p=input.data()+(i+32)%64;
        const size_t n=base+i*17;
        const std::uint64_t randomSeed=(std::uint64_t(rng())<<32)|rng();
        for(auto seed:{std::uint64_t{},randomSeed}) {
            const auto ref=hashProbe(p,n,seed,0);
            for(unsigned j=1;j<4;++j) {
                if(hashProbe(p,n,seed,modes[j])!=ref)return 1;
                ++checked;
            }
        }
    }
    std::fprintf(stderr,"%zu checks passed\n",checked);
    if(argc!=1)return 0;
    std::puts("workers,trial,ahead,ms");
    constexpr unsigned blocks=160,rounds=12;
    std::uint64_t expected[blocks];
    for(size_t i=0;i<blocks;++i)
        expected[i]=hashProbe(input.data()+i*mib+24,mib,i%2?i:0,0);
    for(unsigned workers:{1,20}) {
        std::barrier ready(workers+1);
        std::atomic<unsigned> next;
        unsigned ahead=0;
        std::vector<std::jthread> pool;
        for(unsigned w=0;w<workers;++w)pool.emplace_back([&] {
            for(unsigned t=0;t<4*(rounds+1);++t) {
                ready.arrive_and_wait();
                for(unsigned i;(i=next.fetch_add(1,std::memory_order_relaxed))<blocks;) {
                    if(hashProbe(input.data()+i*mib+24,mib,i%2?i:0,ahead)!=expected[i])std::abort();
                }
                ready.arrive_and_wait();
            }
        });
        for(unsigned t=0;t<=rounds;++t)for(unsigned k=0;k<4;++k) {
            ahead=modes[(t+k)%4];
            next=0;
            auto start=std::chrono::steady_clock::now();
            ready.arrive_and_wait();
            ready.arrive_and_wait();
            auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start);
            if(t)std::printf("%u,%u,%u,%.4f\n",workers,t,ahead,elapsed.count());
        }
    }
}
