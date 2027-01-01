from pathlib import Path
import sys
p=Path(sys.argv[1])
f=p/'slot.hpp'
s=f.read_text()
head=r'''
#include <cstring>
namespace shadow {
struct Row{
    unsigned long long miss,one,three,four,five,overlap,bytes,dist;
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
a="""        }else{
#ifdef MISS_AUDIT
            trace.fail();"""
b="""        }else{
            auto& rows=shadow::totals[experiment==420?2:experiment==650][!initial];
            auto probe=[&](auto& row,U32 d,bool backup){
                ++row.miss;
                if(!d || d>pos-lower+1)return;
                U64 z=MEM_readLE64(p+1)^MEM_readLE64(p+1-d);
                if(backup && d<=pos-lower && MEM_read32(p)==MEM_read32(p-d))++row.overlap;
                if(U32(z)==0)++row.one;
                if(U32(z>>16)==0)++row.three;
                if(U32(z>>24)==0)++row.four;
                if(U32(z>>32)==0)++row.five;
                if(!backup && U32(z>>32)==0){
                    U32 back=U32(BYTE(z>>24)==0)+U32((z&0xffff0000u)==0);
                    if(back)++row.overlap;
                    row.dist+=back;
                }
                if(U32(z>>32)==0)row.bytes+=U32(extend(p+9,d)-p)-5;
            };
            probe(rows[0],r0,false);
            if(r1!=r0)probe(rows[1],r1,true);
            if(r2!=r0 && r2!=r1)probe(rows[2],r2,true);
            ++rows[3].miss;
            if(r0<=pos-lower+1){
                U64 z=MEM_readLE64(p+1)^MEM_readLE64(p+1-r0);
                rows[3].one+=U32(z)==0;
                rows[3].three+=U32(z>>16)==0 && U32(z>>32)!=0;
                rows[3].four+=U32(z>>24)==0 && U32(z>>32)!=0;
                rows[3].five+=U32(z>>32)==0 && U32(z>>24)!=0;
                rows[3].overlap+=U32(z>>16)==0 && U32(z>>32)==0;
                rows[3].bytes+=U32(z>>24)==0 && U32(z>>32)==0;
                rows[3].dist+=U32(z>>8)==0;
            }
#ifdef MISS_AUDIT
            trace.fail();"""
assert s.count(a)==1
f.write_bytes(s.replace(a,b).encode())
