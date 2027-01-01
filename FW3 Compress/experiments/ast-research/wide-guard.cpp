#include "duo-wide.hpp"
#include <cstdio>
#include <cstdlib>
#include <vector>
#include <random>
#include <windows.h>
using namespace wide;
static void check(bool ok){if(!ok)std::abort();}
static Encoder enc;
static Decoder dec;
static B pairs[128],lookup[65536];
static size_t trials=0,compressed=0,bad=0,trim=0,writes=0;
struct Region{
    B* base,*end;
    Region(){
        constexpr size_t n=limit*3;
        base=(B*)VirtualAlloc(nullptr,n+8192,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
        DWORD old;check(base && VirtualProtect(base,4096,PAGE_NOACCESS,&old));
        end=base+4096+n;check(VirtualProtect(end,4096,PAGE_NOACCESS,&old));
    }
    ~Region(){VirtualFree(base,0,MEM_RELEASE);}
};
int main(){
    Region input,wire,output;
#ifdef WIDE_GUARD
    Region candidate;
#endif
    std::mt19937 rng(1452);
    for(U i=0;i<64;++i){
        pairs[i*2]=B(i);pairs[i*2+1]=B(i+1);lookup[i+(i+1)*256]=B(i+1);
    }
    dec.open(pairs);
    auto run=[&](U n,U pattern){
        B* in=input.end-n;
        for(U i=0;i<n;++i){
            U x=rng();
            in[i]=pattern==0?0:pattern==1?B(i&1):pattern==2?B(x):pattern==3?B(i%65):
                  pattern==4?B(x&31):pattern==5?B(std::countr_zero(x)):pattern==6?B(x%(1+(i%256))):B((i&63)==0?x:1);
        }
        B* dst=wire.end-n-3;
#ifdef WIDE_QUARTER
        size_t bytes=enc.write<19,true>(dst,n+3,in,n,lookup);
#else
        size_t bytes=enc.write(dst,n+3,in,n,lookup);
#endif
        check(bytes>=3 && bytes<=n+3);
#ifdef WIDE_GUARD
        auto parallel=candidate.end-bytes;
        check(enc.write<WIDE_GUARD>(parallel,bytes,in,n,lookup)==bytes && !memcmp(parallel,dst,bytes));
        check(enc.write<WIDE_GUARD>(parallel+1,bytes-1,in,n,lookup)==fail);
#endif
        std::memmove(wire.end-bytes,dst,bytes);
        B* src=wire.end-bytes;
#ifdef WIDE_QUARTER
        B* out=output.end-n;
        for(auto read:{&Decoder::read<4,0,1>,&Decoder::read<5,0,1>,&Decoder::read<4,2,1>,&Decoder::read<5,2,1>,
                       &Decoder::read<4,0,4>,&Decoder::read<5,0,4>,&Decoder::read<4,2,4>,&Decoder::read<5,2,4>}){
            if(n)std::memset(out,0xcd,n);
#else
        B* out=output.end-2*limit-1;
        for(auto read:{&Decoder::read<1>,&Decoder::read<2>,&Decoder::read<3>,&Decoder::read<4>,&Decoder::read<5>}){
            std::memset(out,0xcd,n+1);
#endif
            size_t got=0;
            check((dec.*read)(out,got,src,bytes)==bytes && got==n && !std::memcmp(out,in,n));++trials;
        }
        auto reject=[&](size_t size){
            size_t got=0;
#ifdef WIDE_QUARTER
            check(dec.read<5,2,4>(out,got,src,size)==fail);++bad;
#else
            check(dec.read<4>(out,got,src,size)==fail);++bad;
#endif
        };
        reject(bytes-1);
#ifdef WIDE_HYBRID
        check((load24(src)&WIDE_MARK)==WIDE_MARK);
        check(((load24(src)&WIDE_LEN)>>4)==n);
        if(!(load24(src)&WIDE_RAW)){
#else
        if(!(src[2]&128)){
#endif
            ++compressed;
            U head=header;
#ifdef WIDE_TABLES
            B lengths[alpha/2];
            if(U selector=load24(src+3)>>22){
                U w=widths::unpack(lengths,src+6,bytes-6,selector);
                check(w && w<alpha/2);head=14+w;
            }
            B old=src[5];src[5]|=192;reject(bytes);src[5]=old;
#else
            B old=src[6];src[6]=255;reject(bytes);src[6]=old;
#endif
            for(auto k:{0u,1u,2u,3u,4u,5u,6u,head-1,head}){reject(k);++trim;}
            old=src[bytes-1];src[bytes-1]=0;reject(bytes);src[bytes-1]=old;
            old=src[head-8];B hi=src[head-7];src[head-8]=src[head-7]=0;
            reject(bytes);src[head-8]=old;src[head-7]=hi;
#ifdef WIDE_QUARTER
            src[3]^=1;reject(bytes);src[3]^=1;
            U original=load24(src);
            store24(src,(original&~WIDE_LEN)|((n-1)<<4));reject(bytes);
            store24(src,original);
#endif
        }
#ifdef WIDE_QUARTER
        check(enc.write<19,true>(wire.end-(bytes-1),bytes-1,in,n,lookup)==fail);++writes;
#else
        check(enc.write(wire.end-(bytes-1),bytes-1,in,n,lookup)==fail);++writes;
#endif
    };
    for(U p=0;p<8;++p){
        for(U n=0;n<=300;++n)run(n,p);
        for(U i=0;i<100;++i)run(301+rng()%(limit-300),p);
        for(U n:{512u,2048u,16384u,32768u,65536u,limit})for(U d=0;d<=8;++d)run(n-d,p);
    }
    puts("roundtrips,compressed,invalid,truncated,shortWrites");
    printf("%zu,%zu,%zu,%zu,%zu\n",trials,compressed,bad,trim,writes);
}
