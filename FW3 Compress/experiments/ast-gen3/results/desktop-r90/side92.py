from pathlib import Path
import sys
p=Path(sys.argv[1])
f=p/'slot.hpp'
s=f.read_text()
head=r'''
#include <cstring>
namespace shadow {
struct Row{
    unsigned long long total,tag,valid,farther,cover,wide,wideBytes,same;
};
static thread_local Row totals[3][2][4];
extern "C" __declspec(dllexport) void getAttempts(unsigned long long* out){
    static_assert(sizeof totals==3*2*4*8*8);
    std::memcpy(out,totals,sizeof totals);
    std::memset(totals,0,sizeof totals);
}
}
'''
assert s.count('#include <bit>')==1
f.write_bytes(s.replace('#include <bit>','#include <bit>\n'+head).encode())
f=p/'scout.inc'
s=f.read_text()
a='''            start=q;
#ifdef MISS_AUDIT'''
b='''            start=q;
            if constexpr(initial){
            const unsigned span=U32(stop-p);
            auto alternative=[&](U32 old,U32 current,const BYTE* here){
                auto& row=shadow::totals[experiment==420?2:experiment==650][here!=p][span==6?0:span<10?1:span<16?2:3];
                ++row.total;
                row.tag+=((old^current)>>22)==0;
                if(!hit(old,current,here))return;
                const U32 d=U32(here-frame)+1-position(old);
                if(d==r0){++row.same;return;}
                ++row.valid;
                auto tail=extend(here+prefix,d);
                if(tail<=stop)return;
                unsigned extra=unsigned(tail-stop);
                ++row.farther;
                row.cover+=extra;
                if(extra>=4){++row.wide;row.wideBytes+=extra;}
            };
            alternative(left,l,p);
            alternative(right,r,p+1);
            }
#ifdef MISS_AUDIT'''
assert s.count(a)==1
f.write_bytes(s.replace(a,b).encode())
