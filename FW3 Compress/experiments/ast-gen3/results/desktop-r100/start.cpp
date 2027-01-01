#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <bit>
#include <chrono>
#include <cstdint>
using U=uint32_t;
struct Transition{
    U bits[65536];
#include "../../route-transition.inc"
};
static bool check(){
    Transition t;
    for(U key=0;key<65536;++key){
        U expected=0;
        for(U skip=0;skip<3;++skip){
            U i=skip,mask=0;
            while(i<8){
                mask|=1u<<i;
                i+=1+std::popcount((key>>(i*2))&3);
            }
            expected|=(mask|((i-8)<<8))<<(skip*10);
        }
        if(t.bits[key]!=expected)return false;
    }
    return true;
}
int main(int argc,char** argv){
    if(argc!=3 || !check() || !SetThreadAffinityMask(GetCurrentThread(),1))return 1;
    using clock=std::chrono::steady_clock;
    std::puts("pair,arm,load_ns,unload_ns,checked_states");
    for(int i=-2;i<40;++i)for(int k=0;k<2;++k){
        int arm=(i&1)^k;
        auto begin=clock::now();
        HMODULE m=LoadLibraryA(argv[arm+1]);
        auto ready=clock::now();
        if(!m || !GetProcAddress(m,"AstPackOwned"))return 2;
        if(!FreeLibrary(m))return 3;
        auto done=clock::now();
        if(GetModuleHandleA(argv[arm+1]))return 4;
        std::printf("%d,%d,%lld,%lld,196608\n",i,arm,
            (long long)std::chrono::duration_cast<std::chrono::nanoseconds>(ready-begin).count(),
            (long long)std::chrono::duration_cast<std::chrono::nanoseconds>(done-ready).count());
    }
}
