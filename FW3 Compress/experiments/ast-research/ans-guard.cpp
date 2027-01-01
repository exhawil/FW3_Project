#include "residual-ans.hpp"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <windows.h>
using namespace wide;
static void check(bool b){if(!b)std::abort();}
struct Region{
    B* start,*end;
    Region(){
        start=(B*)VirtualAlloc(nullptr,2*limit+8192,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        DWORD old;check(start && VirtualProtect(start,4096,PAGE_NOACCESS,&old));
        end=start+4096+2*limit;check(VirtualProtect(end,4096,PAGE_NOACCESS,&old));
    }
    ~Region(){VirtualFree(start,0,MEM_RELEASE);}
};
static ans::Encoder enc;
static ans::Decoder dec;
static B pairs[128],lookup[65536];
template<U log,U lanes>void run(){
    using M=ans::Model<log>;
    std::mt19937 rng(1498);
    Region input,wire,ref,output;
    U checks=0,rounds=0,coded=0,bad=0;
    for(U f=1;f<M::total;++f){
        auto c=M::price(f,0);
        for(U k:{1u,ans::lower/f,c.threshold/f-1,(0x7fffffffu/f),rng()%(0x7fffffffu/f)}){
            for(int i=-1;i<=1;++i){
                U x=k*f+i;if(!x || x>=1u<<31)continue;
                U q=U((W(x)*c.reciprocal)>>c.shift)+(f==1);
                check(q==x/f);++checks;
            }
        }
    }
    for(U i=0;i<384;++i){
        U n=i<128?i:i<256?i-128+9+M::bytes+4*lanes-32:i<288?limit-(i-256):rng()%limit;
        B* v=input.end-n;
        for(U j=0;j<n;++j){
            U x=rng();
            v[j]=i%8==0?0:i%8==1?B(j&1):i%8==2?B(x):i%8==3?B(j%65):
                 i%8==4?B(x&31):i%8==5?B(std::countr_zero(x)):i%8==6?B(x%(1+(j%256))):B((j&63)==0?x:1);
        }
        B* tmp=ref.end-n-3;
        auto bytes=enc.write<log,lanes,true>(tmp,n+3,v,n,lookup);
        check(bytes>=3 && bytes<=n+3);
        B* p=wire.end-bytes;
        check(enc.write<log,lanes,false,true>(p,bytes,v,n,lookup)==bytes && !memcmp(p,tmp,bytes));
        check(enc.write<log,lanes,false,true>(p+1,bytes-1,v,n,lookup)==fail);
        B* out=output.end-n;
        for(auto read:{&ans::Decoder::read<log,lanes>,&ans::Decoder::read<log,lanes,true>}){
            size_t got=0;
            if(n)std::memset(out,0xcd,n);
            check((dec.*read)(out,got,p,bytes,pairs)==bytes && got==n && !memcmp(v,out,n));
            ++rounds;
        }
        auto reject=[&](size_t length){
            size_t got=0;
            check(dec.read<log,lanes,true>(out,got,p,length,pairs)==fail);++bad;
        };
        reject(bytes-1);
        if(load24(p)&WIDE_RAW)continue;
        ++coded;
        for(U j=1;j<=8;++j)reject(bytes*j/9);
        p[9+M::hiBytes-1]^=128;reject(bytes);p[9+M::hiBytes-1]^=128;
        for(U j=0;j<lanes;++j){
            auto ptr=p+9+M::bytes+4*j;U x;
            std::memcpy(&x,ptr,4);std::memset(ptr,0,4);reject(bytes);
            std::memset(ptr,255,4);reject(bytes);std::memcpy(ptr,&x,4);
        }
        store24(p+6,0xffffff);reject(bytes);
        store24(p+6,0);store24(p+3,0);reject(bytes);
    }
    printf("%u,%u,%u,%u,%u,%u\n",log,lanes,checks,rounds,coded,bad);
}
int main(){
    for(U i=0;i<64;++i){
        pairs[i*2]=B(i);pairs[i*2+1]=B(i+1);lookup[i+(i+1)*256]=B(i+1);
    }
    puts("log,lanes,quotients,roundtrips,compressed,invalid");
    run<10,4>();run<11,4>();run<12,4>();run<13,4>();run<11,8>();
}
