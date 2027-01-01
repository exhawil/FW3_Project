// Exact mask and length-stream tests, independent of the full encoder.
#include "duo-wide.hpp"
#include <cstdio>
#include <cstdlib>
#include <random>
#include <windows.h>
using namespace wide;
static void check(bool ok){if(!ok)std::abort();}
static B lookup[65536];
int main(){
    B v[25];
    for(U j=0;j<25;++j)v[j]=B(j+128);
    U masks=0;
    for(U carry=0;carry<=1;++carry){
        lookup[scan::load(v+7)]=B(carry);
        for(U mask=0;mask<65536;++mask){
            for(U j=0;j<16;++j)lookup[scan::load(v+8+j)]=B((mask>>j)&1?64-j:0);
            uint16_t out[26];out[25]=65535;
            U freq[alpha]{};
            auto t=scan::group<1>(v,25,lookup,out,freq);
            U j=0;
            for(U i=0;i<25;){
                U hit=i==24?0:lookup[scan::load(v+i)];
                U x=hit?255+hit:v[i];
                check(j<t && out[j++]==x && freq[x]);--freq[x];i+=1+!!hit;
            }
            check(j==t && out[25]==65535);
            for(auto c:freq)check(!c);
            ++masks;
        }
    }
    // Check the entire 12-bit dictionary including suffix bits.
    U entries=0;
    for(auto table:{&widths::sparse,&widths::dense}){
        for(U j=0;j<4096;++j){
            U item=table->dec[j];
            auto s=table->enc[item&255];
            check(s.n && s.n==item>>8 && s.bits==(j&((1u<<s.n)-1)));
            ++entries;
        }
    }
    auto pages=(B*)VirtualAlloc(nullptr,8192,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    DWORD old;check(pages && VirtualProtect(pages+4096,4096,PAGE_NOACCESS,&old));
    std::mt19937 rng(1474);
    U counts[3]{},shorts=0,padding=0;
    for(U k=0;k<12000;++k){
        B lengths[160],packed[168],out[160];
        auto next=[&]()->B{
            U x=rng();
            switch(k%6){
                case 0:return B(x%12);
                case 1:return B(x%4+1);
                case 2:return B(x%5?0:x%12);
                case 3:return B(x%4+8);
                case 4:return B((k/6)%12);
                default:return B(x%8?x%4+8:x%12);
            }
        };
        for(auto& b:lengths){auto x=next();b=B(x+16*next());}
        U mode=0,n=widths::pack(packed,lengths,mode);
        check(mode<=2 && n<=160);++counts[mode];
        if(!mode){check(n==160 && !std::memcmp(lengths,packed,n));continue;}
        auto src=pages+4096-8-n;
        std::memcpy(src,packed,n);
        for(U j=0;j<8;++j)src[n+j]=B(rng());
        check(widths::unpack(out,src,n+8,mode)==n && !std::memcmp(lengths,out,160));
        check(!widths::unpack(out,src,n+8,3));
        auto& lut=mode==1?widths::sparse.enc:widths::dense.enc;
        U bits=0;
        for(auto b:lengths)bits+=lut[b].n;
        check(n==(bits+7)/8);
        if(bits&7){
            src[n-1]|=128;
            check(!widths::unpack(out,src,n+8,mode));++padding;
            src[n-1]&=127;
        }
        // Put the final readable byte of each short span at the guard.
        for(U size=0;size<n+8;size+=1+(k%9)){
            auto p=pages+4096-size;
            std::memmove(p,src,size);
            check(!widths::unpack(out,p,size,mode));++shorts;
            std::memcpy(src,packed,n);
        }
    }
    VirtualFree(pages,0,MEM_RELEASE);
    puts("masks,entries,plain,sparse,dense,shorts,padding");
    printf("%u,%u,%u,%u,%u,%u,%u\n",masks,entries,counts[0],counts[1],counts[2],shorts,padding);
}
