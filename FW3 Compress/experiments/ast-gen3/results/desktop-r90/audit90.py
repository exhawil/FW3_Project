from pathlib import Path
import sys
p=Path(sys.argv[1])
f=p/'slot.hpp'
s=f.read_text()
head=r'''
#include <cstring>
namespace shadow {
struct Row{
    unsigned long long total,tag,valid,farther,cover,pay,residual,margin;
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
            const unsigned span=U32(stop-p);
            auto& row=shadow::totals[experiment==420?2:experiment==650][!initial][span==6?0:span<10?1:span<16?2:3];
            ++row.total;
            row.tag+=(((left^l)>>22)==0 || ((right^r)>>22)==0);
            using Layout=tier::Layout<10>;
            auto price=[&](const BYTE* begin,const BYTE* finish,U32 d){
                U32 gap=U32(begin-anchor);
                U32 width=(d==localRoute.state.a || d==localRoute.state.b || d==localRoute.state.c || d<=4)?
                    0:std::bit_width(d+3)-1;
                return int(width+(Layout::gap.classify(gap)>>8)+(Layout::match(gap,U32(finish-begin)-3)>>8));
            };
            int base=price(q,stop,r0),best=0,charge=0;
            unsigned count=0,cover=0;
            auto alternative=[&](U32 old,U32 current,const BYTE* here){
                if(!hit(old,current,here))return;
                const U32 d=U32(here-frame)+1-position(old);
                if(d==r0)return;
                ++count;
                auto tail=extend(here+prefix,d);
                if(tail<=stop)return;
                while(here>anchor && here-d>first && here[-1]==(here-d)[-1])--here;
                unsigned extra=unsigned(tail-stop);
                cover=std::max(cover,extra);
                int cost=price(here,tail,d)-base;
                int gain=6*(int(extra)+int(q-here))-cost;
                if(gain>best){best=gain;charge=cost;}
            };
            alternative(left,l,p);
            alternative(right,r,p+1);
            row.valid+=count!=0;
            row.farther+=cover!=0;
            row.cover+=cover;
            row.pay+=best>0;
            row.residual+=charge>0?charge:0;
            row.margin+=best;
#ifdef MISS_AUDIT'''
assert s.count(a)==1
f.write_bytes(s.replace(a,b).encode())
