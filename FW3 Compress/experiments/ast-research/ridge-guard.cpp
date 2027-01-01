#include <windows.h>
#include <array>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <random>
#include <immintrin.h>
extern "C" {
#include "compress/zstd_compress_internal.h"
}
#include "gap-anchor.hpp"
#define RIDGE_LAB 25
#include "ridge.hpp"
static void require(bool v){if(!v)std::abort();}
static auto hash6=[](U64 x){return (x*prime7bytes)<<16;};
static auto cell=[](U64 h){return h>>56;}; // Force collisions in a small index.
static auto tag=[](U64,U64 h,U32 pos){return (U32(h>>36)<<22)|pos;};
using Index=std::array<U32,256>;
static unsigned adjacent=0,aliases=0,reps=0,tags=0,commits=0;
static unsigned score(const BYTE* s){return BYTE(s[0]^(s[1]*2)^0x57);}
static const BYTE* scalar(const BYTE* p,const BYTE* anchor,const BYTE* end,const BYTE* frame,
                          U32 last,Index& tab){
    for(;;){
#ifdef PULSE_GUARD
        if(end-p<68)return p+std::min<size_t>(end-p,2+size_t(p-anchor)/128);
        auto t=p+4;
        while(t<p+68 && (*t&63))++t;
        if(t==p+68)++adjacent; // Marker-free tiles in this test.
#else
        size_t delta=32-(size_t(p-anchor)%32);
        if(size_t(end-p)<delta+40)return p+std::min<size_t>(32,end-p);
        const BYTE* q=p+delta;
        const BYTE* t=q;
        for(unsigned j=1;j<32;++j)if(score(q+j)<score(t))t=q+j;
        if(t==p+1){++t;++adjacent;}
#endif
        if(end-t<12)return t;
        U64 a=hash6(MEM_readLE64(t)),b=hash6(MEM_readLE64(t+1));
        U32 pos=U32(t-frame)+1;
        if(last<=pos+1 && !std::memcmp(t+2,t+2-last,4)){++reps;return t;}
        if((tab[cell(a)]>>22)==((a>>36)&1023) || (tab[cell(b)]>>22)==((b>>36)&1023)){
            ++tags;return t;
        }
        aliases+=cell(a)==cell(b);
        tab[cell(a)]=tag(0,a,pos);tab[cell(b)]=tag(0,b,pos+1);++commits;p=t;
    }
}
int main(){
    auto mem=(BYTE*)VirtualAlloc(nullptr,24576,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    DWORD old;require(mem && VirtualProtect(mem,4096,PAGE_NOACCESS,&old) &&
        VirtualProtect(mem+20480,4096,PAGE_NOACCESS,&old));
    const auto end=mem+20480;
    std::mt19937 rng(1429);
    unsigned tests=0;
    for(unsigned k=0;k<128;++k){
        for(auto q=mem+4096;q!=end;++q)*q=k<2?BYTE(k):BYTE(rng());
        Index init;
        for(auto& x:init)x=rng();
        for(unsigned n=12;n<=2048;n+=(n<160?1:41)){
            auto p=end-n;
            for(unsigned phase=0;phase<32;++phase){
                const BYTE* anchor=p-4096-phase;
                auto expected=init,actual=init;
                U32 last=k<2?1:(k%3==0?65536:1+rng()%8000);
                auto x=scalar(p,anchor,end,mem+4096,last,expected);
#ifdef PULSE_GUARD
                auto y=ridge::pulse<16>(p,anchor,end,mem+4096,1,last,actual.data(),hash6,cell,tag);
#else
                auto y=ridge::walk<0>(p,anchor,end,mem+4096,1,last,actual.data(),hash6,cell,tag);
#endif
                require(x==y && y>p && y<=end && expected==actual);
                ++tests;
            }
        }
    }
    require(adjacent && aliases && reps && tags && commits);
#ifdef PULSE_GUARD
    puts("cases,empty,alias,repeat,tag,miss");
#else
    puts("cases,adjacent,alias,repeat,tag,miss");
#endif
    printf("%u,%u,%u,%u,%u,%u\n",tests,adjacent,aliases,reps,tags,commits);
    VirtualFree(mem,0,MEM_RELEASE);
}
