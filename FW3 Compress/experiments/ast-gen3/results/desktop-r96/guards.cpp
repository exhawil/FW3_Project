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
static void guard(){
    constexpr size_t pageSize=4096,roomBytes=16384;
    auto base=(Byte*)VirtualAlloc(nullptr,roomBytes+pageSize*2,MEM_RESERVE,PAGE_NOACCESS);
    need(base!=nullptr);
    auto arena=base+pageSize;
    need(VirtualAlloc(arena,roomBytes,MEM_COMMIT,PAGE_READWRITE)==arena);
    size_t count=0;
    auto compare=[&](const Bytes& raw,size_t origin){
        auto n=raw.size();
        auto x=raw;auto y=raw;
        targets::scan<false,2,0,false,false>(x,origin);
        targets::operand::pipeline<false,534>(y,origin);
        need(x==y);
        for(auto q:{arena,arena+roomBytes-n}){
            std::memcpy(q,raw.data(),n);
            Output out(q,n);
            targets::operand::forward99(out,origin);
            need(!std::memcmp(x.data(),q,n));
            targets::operand::pipeline<true,534>(out,origin);
            need(!std::memcmp(raw.data(),q,n));
            ++count;
        }
    };
    std::mt19937 rng(993);
    constexpr Byte ops[]={0,232,233,255,137,139,141,5,0,255,232,0,37,69,197,125};
    for(size_t n=1;n<=roomBytes;++n){
        Bytes raw(n);
        for(auto& v:raw)v=(n%2)?ops[rng()%16]:Byte(rng());
        compare(raw,(rng()%256)*roomBytes);
    }
    for(unsigned n:{69,70,127,128,129,132,133,134,191,192,193,196,197,198}){
        for(unsigned i=51;i<=69;++i)for(unsigned j=56;j<=77;++j){
            for(unsigned type=0;type<4;++type){
                Bytes raw(n,0);
                if(i+1<n){raw[i]=(type&1)?0x89:0xe8;raw[i+1]=5;}
                if(j+1<n){raw[j]=(type&2)?0xff:0xe9;raw[j+1]=5;}
                compare(raw,255*roomBytes);
            }
        }
    }
    need(VirtualFree(base,0,MEM_RELEASE)!=0);
    printf("%zu guarded forward/scalar/534 comparisons and inverse restores passed\n",count);
}
}
int wmain()try{isolated::guard();return 0;}catch(...){return 1;}
