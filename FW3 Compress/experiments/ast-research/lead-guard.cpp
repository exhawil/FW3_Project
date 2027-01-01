// No adapter. Exercise each key-local marker at a protected page.
#include <windows.h>
#include <algorithm>
#include <bit>
#include <cstdio>
#include <random>
#include <utility>
#include <immintrin.h>
extern "C" {
#include "compress/zstd_compress_internal.h"
}
#include "gap-anchor.hpp"
#define RIDGE_LAB 180
#include "ridge.hpp"

static size_t scalar(const BYTE* p,unsigned k){
    unsigned t=k%16;
    constexpr unsigned offsets[]={1,2,3,4,5,1,2,3,4,5,1,2,4,1,2,4};
    for(unsigned i=4;i<68;++i){
        unsigned a=p[i],b=p[i+offsets[t]];
        if(a%(k<16?64:128)==0)return i;
        if(t<5?a==b:t<10?!b:t<13?a%128==b%128:(a+b)%128==0)return i;
    }
    return 68;
}
template<size_t... I>
static auto makeSteps(std::index_sequence<I...>){
    static size_t (*steps[])(const BYTE*)={ridge::leadStep<unsigned(I)>...};
    return steps;
}
int main(){
    auto steps=makeSteps(std::make_index_sequence<32>{});
    auto page=(BYTE*)VirtualAlloc(nullptr,8192,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    DWORD old;
    if(!page || !VirtualProtect(page+4096,4096,PAGE_NOACCESS,&old))return 1;
    std::mt19937 random(1443);
    size_t tests=0,empty=0,first=0,last=0;
    for(unsigned len=73;len<=200;++len){
        auto p=page+4096-len;
        for(unsigned row=0;row<257;++row){
            for(unsigned j=0;j<len;++j)p[j]=row<65?BYTE(j+1):BYTE(random());
            if(row<64)p[row+4]=0;
            for(unsigned k=0;k<32;++k){
                auto step=steps[k](p);
                if(step!=scalar(p,k))return 2;
                ++tests;empty+=step==68;first+=step==4;last+=step==67;
            }
        }
    }
    if(!VirtualFree(page,0,MEM_RELEASE) || !empty || !first || !last)return 3;
    puts("cases,empty,first,last");
    printf("%zu,%zu,%zu,%zu\n",tests,empty,first,last);
}
