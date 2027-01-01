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
#include "route-operand.inc"
}
using namespace targets;
using Fn=void(*)(Output,size_t);
// Scan, then scan with the exact streaming digest in use for writable blocks.
template<bool next,bool digest>
__declspec(noinline) static uint64_t runTileBatch(Output data,Input map){
    XXH3_state_t state;
    if constexpr(digest){
        XXH3_INITSTATE(&state);
        XXH3_64bits_reset(&state);
    }
    for(size_t i=0,off=0;off<data.size();++i,off+=16384){
        auto tile=data.subspan(off,std::min<size_t>(16384,data.size()-off));
        if constexpr(digest)XXH3_64bits_update(&state,tile.data(),tile.size());
        if(map[i/8]&(1u<<(i%8))){
            if constexpr(next)operand::forward99(tile,off);
            else operand::pipeline<false,534>(tile,off);
        }
    }
    if constexpr(digest)return XXH3_64bits_digest(&state);
    return 0;
}
static void compare(const fs::path& path){
    auto src=input(path);Bytes ref(limit),work(limit);
    std::array<Byte,32> map{};
    using Run=uint64_t(*)(Output,Input);
    Run methods[]={runTileBatch<false,false>,runTileBatch<true,false>,
                   runTileBatch<false,true>,runTileBatch<true,true>};
    puts("round,method,tiles,bytes,ms,cycles");
    for(int r=-1;r<10;++r){
        double elapsed[4]{};
        ULONG64 ticks[4]{};
        size_t seen=0,bytes=0;
        for(size_t base=0;base<src.size();base+=limit){
            size_t n=std::min(limit,src.size()-base);
            auto raw=Input(src).subspan(base,n);
            unsigned hits=0;
            if(!choose(466,raw,map,25,&hits)||!selectSearch(573,hits,n))continue;
            for(auto c:map)seen+=std::popcount(c);
            bytes+=n;
            std::memcpy(ref.data(),raw.data(),n);
            auto gold=striped<false>(Input(ref).first(n),Output(ref).first(n),map,534);
            need(gold==XXH3_64bits(raw.data(),n));
            for(unsigned slot=0;slot<4;++slot){
                unsigned id=slot^((r+1+base/limit)%4);
                std::memcpy(work.data(),raw.data(),n);
                ULONG64 tc,td;need(QueryThreadCycleTime(GetCurrentThread(),&tc));
                auto start=Clock::now();
                auto hash=methods[id](Output(work).first(n),map);
                elapsed[id]+=ms(Clock::now()-start);
                need(QueryThreadCycleTime(GetCurrentThread(),&td));ticks[id]+=td-tc;
                need(hash==(id>=2?gold:0) && !std::memcmp(work.data(),ref.data(),n));
            }
        }
        for(unsigned i=0;i<4;++i)
            printf("%d,%u,%zu,%zu,%.5f,%llu\n",r,i,seen,bytes,elapsed[i],ticks[i]);
        fflush(stdout);
    }
}
}
int wmain(int argc,wchar_t** argv)try{
    need(argc==3); need(SetThreadAffinityMask(GetCurrentThread(),1)!=0);
    isolated::compare(argv[1]);return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
