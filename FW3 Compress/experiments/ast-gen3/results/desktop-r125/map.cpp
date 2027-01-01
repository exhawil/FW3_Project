#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "stripe.hpp"
using namespace stripe;
struct Sample{uint16_t n,f[53];};
static_assert(sizeof(Sample)==108);
using Table=std::array<uint16_t,271>;
void check(bool ok){if(!ok)std::abort();}
template<int mode>__declspec(noinline) void build(const Sample& s,Table& tab){
    U at[53];B labels[256];U head=0;
    for(U i=0;i<s.n;++i){
        U n=s.f[i];if(!n)continue;
        if constexpr(mode<0){
            at[i]=head;
            for(U j=0;j<n;++j,++head)labels[rev(head,8)]=B(i);
        }else{
            emit<mode>(tab.data()+head,head,n);
            head+=n;
        }
    }
    if constexpr(mode<0)for(U j=0;j<256;++j)tab[at[labels[j]]++]=uint16_t(256+j);
}
template<int mode>void verify(){
    for(U h=0;h<256;++h)for(U n=1;n<=256-h;++n){
        Table tab{};
        emit<mode>(tab.data()+h,h,n);
        U k=h;
        for(U i=0;i<256;++i)if(rev(i,8)-h<n)check(tab[k++]==256+i);
        check(k==h+n);
        for(U i=0;i<h;++i)check(!tab[i]);
        for(U i=k+15;i<tab.size();++i)check(!tab[i]);
    }
}
int main(int argc,char** argv){
    check(argc==2 && SetThreadAffinityMask(GetCurrentThread(),1));
    verify<0>();verify<1>();
    auto f=std::fopen(argv[1],"rb");check(f!=nullptr);
    Sample s; std::vector<Sample> samples;
    while(std::fread(&s,sizeof(s),1,f)==1){
        U sum=0;check(s.n<=53);
        for(U i=0;i<s.n;++i)sum+=s.f[i];check(sum==256);
        samples.push_back(s);
    }
    check(!samples.empty() && !std::ferror(f) && size_t(std::ftell(f))==samples.size()*sizeof(s));
    std::fclose(f);
    Table tab{},ref{};
    for(auto& sample:samples){
        build<-1>(sample,ref);build<0>(sample,tab);check(!std::memcmp(tab.data(),ref.data(),512));
        build<1>(sample,tab);check(!std::memcmp(tab.data(),ref.data(),512));
    }
    LARGE_INTEGER freq,a,b;QueryPerformanceFrequency(&freq);
    puts("trial,mode,maps,ms,check");
    for(int r=-1;r<12;++r)for(int j=0;j<3;++j){
        int m=(r+3+j)%3;
        auto fn=m==0?build<-1>:m==1?build<0>:build<1>;
        uint64_t total=0;
        QueryPerformanceCounter(&a);
        for(auto& x:samples){fn(x,tab);total+=tab[0]+tab[84]+tab[255];}
        QueryPerformanceCounter(&b);
        printf("%d,%d,%zu,%.6f,%llu\n",r,m,samples.size(),1000.*(b.QuadPart-a.QuadPart)/freq.QuadPart,total);
    }
}
