#pragma once
#ifdef LITERAL_ALIAS
#include "literal-frame.hpp"
#endif
namespace probe {
struct Guard{
    Byte* p;
    static constexpr size_t cap=wide::limit+4096;
    Guard(){
        p=static_cast<Byte*>(VirtualAlloc(nullptr,cap+8192,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
        DWORD old;
        check(p && VirtualProtect(p,4096,PAGE_NOACCESS,&old));
        check(VirtualProtect(p+4096+cap,4096,PAGE_NOACCESS,&old));
    }
    Byte* edge(size_t n,bool right){check(n<=cap);return p+4096+(right?cap-n:0);}
    ~Guard(){VirtualFree(p,0,MEM_RELEASE);}
};
static Guard input,dest;
static U valid=0,truncated=0,damaged=0,overlap=0;
#ifdef LITERAL_ALIAS
static U aliased=0,sections=0;
template<class F>static void alias(Input raw,Input encoded,F write){
    ++sections;
    for(auto gap:{0u,1u,7u,61u,1024u})for(bool right:{false,true}){
        size_t size=raw.size()+3+gap;
        auto p=input.edge(size,right);
        std::memcpy(p+3+gap,raw.data(),raw.size());
        auto written=write(p,raw.size()+3,p+3+gap);
        check(written==encoded.size() && !memcmp(p,encoded.data(),written));
        auto out=dest.edge(wide::phraseSpace,right);
        size_t got=0;
        // Also check that the section stops before the following commands.
        check(wide::readPlanned(dec,out,got,p,size)==written && got==raw.size() && !memcmp(out,raw.data(),got));
        ++aliased;
    }
}
#endif
static void inspect(Input bytes,Input raw){
    auto n=bytes.size();
    check(n>12 && split::mixed(bytes));
    for(bool right:{false,true}){
        auto out=dest.edge(wide::phraseSpace,right);
        auto write=[&](size_t len){
            auto x=input.edge(len,right);std::memcpy(x,bytes.data(),len);return x;
        };
        auto reject=[&](Byte* x,size_t len){
#ifdef LITERAL_ALIAS
            size_t got=0;
            check(wide::readPlanned(dec,out,got,x,len)==wide::fail);
#else
            try{split::restore({x,len},out);}
            catch(const std::runtime_error&){return;}
            check(false);
#endif
        };
        auto x=write(n);
        check(split::restore({x,n},out)==raw.size() && !std::memcmp(out,raw.data(),raw.size()));++valid;
#ifdef LITERAL_ALIAS
        size_t got=0;
        check(wide::readPlanned(dec,out,got,x,n)==n && got==raw.size() && !memcmp(out,raw.data(),got));
#endif
        auto corrupt=[&](size_t off,U value){
            check(off+3<=n);wide::store24(x+off,value);reject(x,n);++damaged;
            std::memcpy(x+off,bytes.data()+off,3);
        };
        corrupt(3,1u<<21);
        corrupt(3,(1u<<21)+wide::limit);
        corrupt(6,wide::limit);
        corrupt(9,0);
        corrupt(9,wide::limit+1);
#ifdef LITERAL_ALIAS
        U tail=6;
        for(U k=0;k<(wide::load24(x+3)&0x1fffff);++k)tail+=6+wide::load24(x+tail+3);
        corrupt(tail,wide::load24(x+tail)^16);
        corrupt(tail,wide::load24(x+tail)|WIDE_RAW);
#endif
        if((wide::load24(x+3)&0x1fffff)>1){corrupt(12+wide::load24(x+9),0);++overlap;}
        for(size_t len:{size_t(0),size_t(2),size_t(5),size_t(11),n/2,n-1}){
            reject(write(len),len);++truncated;
        }
    }
}
}
