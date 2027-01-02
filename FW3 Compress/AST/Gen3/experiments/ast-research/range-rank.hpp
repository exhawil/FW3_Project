#pragma once
#include "run-copy.hpp"
namespace streamlab::spanrun {
alignas(64) inline constexpr B permute[4][16]={
    {12,13,14,15,0,1,2,3,4,5,6,7,128,128,128,128},
    {0,1,2,3,4,5,6,7,8,9,10,11,128,128,128,128},
    {4,5,6,7,0,1,2,3,8,9,10,11,128,128,128,128},
    {8,9,10,11,0,1,2,3,4,5,6,7,128,128,128,128}};
template<U method>struct Recent{
    History h;
    __m128i window=_mm_setr_epi32(1,4,8,0);
    U next(U r){
        if constexpr(!method)return runner::expand(h,r);
        if constexpr(method>=3 && method<=5){
            U id=r<4?r:0;
            auto mask=_mm_load_si128((const __m128i*)permute[id]);
            if constexpr(method==3){
                window=_mm_shuffle_epi8(_mm_insert_epi32(window,int(r-3),3),mask);
            }else if constexpr(method==5){
                auto last=_mm_slli_si128(_mm_cvtsi32_si128(int(r-3)),12);
                window=_mm_shuffle_epi8(_mm_or_si128(window,last),mask);
            }else{
                // Lane 3 is always zero after the shuffle.
                window=_mm_or_si128(_mm_shuffle_epi8(window,mask),_mm_cvtsi32_si128(int(r>3?r-3:0)));
            }
            return U(_mm_cvtsi128_si32(window));
        }
        U d=r-3;
#if defined(__clang__) && defined(__x86_64__)
        if constexpr(method==2){
            // Carry the old B/C in registers. d, b and c change before
            // the final read of a and r, so all three are early clobbers.
            __asm__("cmpl $3, %4\n\t"
                    "cmovel %2, %0\n\tcmovael %1, %2\n\t"
                    "cmpl $2, %4\n\tcmovel %1, %0\n\t"
                    "cmovbl %3, %0\n\tcmovael %3, %1"
                : "+&r"(d),"+&r"(h.b),"+&r"(h.c) : "r"(h.a),"r"(r) : "cc");
            return h.a=d;
        }
#endif
        if(r==3)d=h.c;
        if(r>=3)h.c=h.b;
        if(r==2)d=h.b;
        if(r<2)d=h.a;
        if(r>=2)h.b=h.a;
        return h.a=d;
    }
};
template<U mode>struct Fast{
    static constexpr bool sum=mode&64,largeGap=mode&128,strict=mode&256;
    static constexpr U gap=largeGap?32:16;
    W gaps=0,matches=0;
    void add(Cmd* cmd,U j,U l,U m,U r,B*,size_t,size_t){
        if constexpr(sum){gaps+=l;matches+=m;}
        cmd[j]={l,m,r};
    }
    template<U width>static size_t apply(B* dst,size_t cap,size_t prior,const B* lit,size_t len,const Cmd* cmds,U count){
        Recent<mode&15> history;
        constexpr U stride=(mode&512)?32:16;
        static_assert(width%stride==0);
        static_assert(mode==691);
        size_t pos=0,read=0;
        for(auto p=cmds;p!=cmds+count;++p){
            auto [l,m,r]=*p;
            U d=history.next(r);
            auto out=dst+pos;
            size_t at=pos+l,after=at+m;
            if(d-1>=prior+at)return runner::bad;
            if((after+width-1<=cap)&(read+l+gap<=len)&(d>=m)){
                std::memcpy(out,lit+read,gap);
                for(U j=gap;j<l;j+=gap)std::memcpy(out+j,lit+read+j,gap);
                auto q=out+l;
                for(U j=0;j<width;j+=stride)std::memmove(q+j,q+j-d,stride);
                for(U j=width;j<m;j+=stride)std::memcpy(q+j,q+j-d,stride);
            }else{
                if(read+l>len || after>cap)return runner::bad;
                if(l)std::memcpy(out,lit+read,l);
                runner::scatter(out+l,d,m);
            }
            pos=after;read+=l;
        }
        if(pos+len-read>cap)return runner::bad;
        if(read<len)std::memcpy(dst+pos,lit+read,len-read);
        return pos+len-read;
    }
    size_t finish(B* dst,size_t cap,size_t prior,const B* lit,size_t len,Cmd* cmds,U count){
        if(len>cap)return runner::bad;
        if constexpr(sum)if(gaps>len || matches+len>cap)return runner::bad;
        constexpr U size=(mode>>4)&3;
        if constexpr(size==3){
            W projected=sum?matches:cap-len;
            constexpr U threshold=(mode&1024)?30:21;
            if(projected>W(count)*threshold)return apply<(mode&2048)?96:64>(dst,cap,prior,lit,len,cmds,count);
            return apply<32>(dst,cap,prior,lit,len,cmds,count);
        }else return apply<32+size*16>(dst,cap,prior,lit,len,cmds,count);
    }
};
}
