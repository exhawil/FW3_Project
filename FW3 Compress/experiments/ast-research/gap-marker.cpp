// Standalone guarded differential check of the two selected policies.
#include <windows.h>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <immintrin.h>
using U64=uint64_t;
using U32=uint32_t;
using U16=uint16_t;
#define WALK_FIXED 715
#include "gap-lab.hpp"
int main(){
    SYSTEM_INFO si;GetSystemInfo(&si);
    auto n=si.dwPageSize;
    auto page=static_cast<BYTE*>(VirtualAlloc(nullptr,2*n,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    if(!page || n<256)return 1;
    auto end=page+n;
    DWORD prior;
    if(!VirtualProtect(end,n,PAGE_NOACCESS,&prior))return 2;
    unsigned count=0,choices=0;
    U32 state=42;
    auto next=[&](){state=state*1664525u+1013904223u;return BYTE(state>>24);};
    for(unsigned avail=0;avail<=144;++avail){
        auto p=end-avail;
        for(unsigned k=0;k<321;++k){
            if(k<=64){
                std::memset(p,1,avail);
                if(k<64 && 4+k<avail)p[4+k]=BYTE((k&3)*64);
            }else for(unsigned i=0;i<avail;++i)p[i]=next();
            for(unsigned run:{0u,63u,64u,65u,127u,128u,129u,256u,8192u,131071u}){
                size_t base=2+(run>>7),expected=base;
                if(run>=64 && avail>=68){
                    expected=4;
                    while(expected<68 && p[expected]%64!=0)++expected;
                }
                if(gapLab::marker<715>(p,end,run,base)!=expected)return 3;
                if(gapLab::marker<757>(p,end,run,base)!=expected)return 6;
                ++count;
            }
            if(avail>=8){
                U64 word=0;
                std::memcpy(&word,p,8);
                if(gapLab::right<687>(word)!=(p[7]==0?2u:1u))return 4;
                ++choices;
            }
        }
    }
    if(!VirtualFree(page,0,MEM_RELEASE))return 5;
    // Cross the 75% decision boundary from each side, including an
    // uneven final block. Compare with a separate missing-byte budget.
    for(unsigned a=0;a<9;++a)for(unsigned b=0;b<9;++b){
        gapLab::History state{};
        size_t total=0,matched=0;
        for(unsigned j=0;j<32;++j){
            size_t length=j==31?65539:131072;
            unsigned q=(j&1)?a:b;
            size_t copied=q==0?0:q==8?length:length/4+q-4;
            total+=length;matched+=copied;
            bool expected=copied<=length/4 && matched<=total/4;
            if(state.update<757>(length,length-copied,j*11)!=expected)return 7;
        }
    }
#if defined(_M_AVX2) || defined(__AVX2__)
    constexpr unsigned vector=1;
#else
    constexpr unsigned vector=0;
#endif
    std::printf("%u,%u,%u\n",vector,count,choices);
    return 0;
}
