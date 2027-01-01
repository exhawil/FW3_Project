#include "match-end.hpp"
#include <windows.h>
#include <cstdio>
#include <initializer_list>
using namespace matchend;
int main(){
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    const size_t page=info.dwPageSize,capacity=132*1024;
    if(capacity%page)return 1;
    auto region=static_cast<Byte*>(VirtualAlloc(nullptr,capacity+2*page,MEM_RESERVE,PAGE_NOACCESS));
    if(!region)return 2;
    auto p=static_cast<Byte*>(VirtualAlloc(region+page,capacity,MEM_COMMIT,PAGE_READWRITE));
    if(!p)return 3;
    using Fn=const Byte* (*)(const Byte*,const Byte*,const Byte*);
    constexpr Fn runs[]={find<1>,find<2>,find<3>,find<4>,find<5>,find<6>,find<7>,find<8>};
    unsigned long long cases=0;
    for(unsigned tail=0;tail<2;++tail)for(unsigned distance=1;distance<=80;++distance){
        for(unsigned n=0;n<=132;++n){
            Byte* b=tail?p+capacity-n-distance:p;
            auto a=b+distance;
            for(unsigned i=0;i<distance+n;++i)b[i]=Byte((i%distance)*71+19);
            for(unsigned k=0;k<=n;++k){
                if(k<n)a[k]^=Byte(1u<<(k%8));
                for(auto test:runs){
                    if(test(a,b,a+n)!=a+k)return 4;
                    ++cases;
                }
                if(k<n)a[k]^=Byte(1u<<(k%8));
            }
        }
    }
    constexpr unsigned n=131072;
    auto a=p+capacity-n;
    std::memset(p,0,capacity);
    for(unsigned d:{1u,17u,64u,4096u})for(unsigned k:{0u,63u,4095u,4096u,n-1,n}){
        if(k<n)a[k]=1;
        for(auto test:runs){
            if(test(a,a-d,a+n)!=a+k)return 5;
            ++cases;
        }
        if(k<n)a[k]=0;
    }
    if(!VirtualFree(region,0,MEM_RELEASE))return 6;
    puts("modes,checks");printf("8,%llu\n",cases);
    return 0;
}
