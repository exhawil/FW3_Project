#define wmain bench_main96
#include "bench.cpp"
#undef wmain
#include <bit>
#include <immintrin.h>
#include <array>
namespace isolated {
using Byte=unsigned char;
using Input=std::span<const Byte>;
using Output=std::span<Byte>;
static constexpr size_t limit=4194304;
static void expect(bool b){need(b);}
#include "relocate.hpp"
#include "targets.hpp"
namespace targets::operand {
#include "masks.inc"
#include "forward96.inc"
#include "slots.inc"
#include "seam.inc"
#include "tail.inc"
}
using namespace targets;
using Fn=void(*)(Output,size_t);
#if ROUND==96
static constexpr Fn methods[]={operand::pipeline<false,534>,
    operand::lanes96<1>,operand::lanes96<2>,operand::lanes96<3>,operand::lanes96<4>,
    operand::lanes96<5>,operand::lanes96<6>,operand::lanes96<7>,operand::lanes96<8>,
    operand::lanes96<9>,operand::lanes96<11>,operand::lanes96<13>};
#elif ROUND==97
static constexpr Fn methods[]={operand::pipeline<false,534>,
    operand::forward96,
    operand::slots97<0>,
    operand::slots97<1>,
    operand::slots97<2>,
    operand::slots97<3>,
    operand::slots97<4>,
    operand::slots97<5>,
    operand::slots97<6>,
    operand::slots97<7>,
    operand::slots97<8>,
    operand::slots97<9>,
    operand::slots97<10>,
    operand::slots97<11>};
#elif ROUND==98
static constexpr Fn methods[]={operand::pipeline<false,534>,
    operand::forward96, operand::slots97<1>,
    operand::seam98<0>,
    operand::seam98<1>,
    operand::seam98<2>,
    operand::seam98<3>,
    operand::seam98<4>,
    operand::seam98<5>,
    operand::seam98<6>,
    operand::seam98<7>,
    operand::seam98<8>,
    operand::seam98<9>,
    operand::seam98<10>,
    operand::seam98<11>,
    operand::seam98<12>,
    operand::seam98<13>,
    operand::seam98<14>};
#elif ROUND==99
static constexpr Fn methods[]={operand::pipeline<false,534>,
    operand::forward96, operand::seam98<2>,
    operand::edge99<1>,
    operand::edge99<2>,
    operand::edge99<3>,
    operand::edge99<6>,
    operand::edge99<7>,
    operand::edge99<10>,
    operand::edge99<11>,
    operand::edge99<17>,
    operand::edge99<18>,
    operand::edge99<19>,
    operand::edge99<22>,
    operand::edge99<23>,
    operand::edge99<26>,
    operand::edge99<27>};
#else
#error Missing comparison round
#endif
static void tests(){
    std::mt19937 rng(11);
    constexpr Byte ops[]={0,232,233,255,137,139,141,5,0,255,232,0,37,69,197,125};
    for(size_t n=1;n<=16384;n+=n<512?1:311){
        Bytes raw(n);
        for(unsigned r=0;r<8;++r){
            for(auto& v:raw)v=r<5?ops[rng()%16]:Byte(rng());
            auto ref=raw;
            scan<false,2,0,false,false>(ref,3145728);
            for(auto fn:methods){
                auto x=raw;
                fn(x,3145728);need(x==ref);
                operand::pipeline<true,534>(x,3145728);
                need(x==raw);
            }
        }
    }
}
static void run(const fs::path& name,int loops){
    auto src=input(name);Bytes ref(limit),work(limit);
    std::array<Byte,32> map{};
    std::vector<std::pair<size_t,size_t>> tiles;
    puts("round,method,tiles,ms,cycles");
    for(int r=-1;r<loops;++r){
        std::array<double,std::size(methods)> elapsed{};
        std::array<ULONG64,std::size(methods)> ticks{};
        size_t seen=0;
        for(size_t base=0;base<src.size();base+=limit){
            size_t n=std::min(limit,src.size()-base);
            auto raw=Input(src).subspan(base,n);
            unsigned hits=0;
            if(!choose(466,raw,map,25,&hits)||!selectSearch(573,hits,n))continue;
            tiles.clear();
            for(size_t i=0;i*16384<n;++i)if((map[i/8]>>(i%8))&1)
                tiles.emplace_back(i*16384,std::min<size_t>(16384,n-i*16384));
            seen+=tiles.size();
            std::memcpy(ref.data(),raw.data(),n);
            for(auto [pos,len]:tiles)methods[0](Output(ref).subspan(pos,len),pos);
            for(unsigned slot=0;slot<std::size(methods);++slot){
                unsigned id=(slot+(r+1)*5+base/limit)%std::size(methods);
                auto fn=methods[id];
                std::memcpy(work.data(),raw.data(),n);
                ULONG64 tc,td;need(QueryThreadCycleTime(GetCurrentThread(),&tc));
                auto start=Clock::now();
                for(auto [pos,len]:tiles)fn(Output(work).subspan(pos,len),pos);
                elapsed[id]+=ms(Clock::now()-start);
                need(QueryThreadCycleTime(GetCurrentThread(),&td));ticks[id]+=td-tc;
                need(!std::memcmp(work.data(),ref.data(),n));
            }
        }
        for(unsigned id=0;id<std::size(methods);++id)
            printf("%d,%u,%zu,%.5f,%llu\n",r,id,seen,elapsed[id],ticks[id]);
        fflush(stdout);
    }
}
}
int wmain(int argc,wchar_t** argv)try{
    need(argc==3); need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);
    isolated::tests();isolated::run(argv[1],std::stoi(argv[2]));return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
