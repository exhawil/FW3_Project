from pathlib import Path
import sys
p=Path(sys.argv[1])
f=p/'slot.hpp'
s=f.read_text()
head=r'''
#include <cstring>
namespace shadow {
struct Row { unsigned long long probes,hits,bytes,conflicts,blocked,freeBytes,gap0,gap1; };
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
def before(mark,text):
    global s
    assert s.count(mark)==1
    s=s.replace(mark,text+mark)
before('    auto attempt=',r'''    auto& record=shadow::totals[experiment==420?2:experiment==650];
    const BYTE* pending[4]={};
    U32 sizes[4]={};
    auto track=[&](int i,const BYTE* at,U32 d,bool longer){
        auto& row=record[0][i];
        ++row.probes;
        if(!d || at-first<d)return;
        U32 diff=MEM_readLE32(at)^MEM_readLE32(at-d);
        if(longer?diff!=0:(diff==0 || (diff&0xffffff)!=0))return;
        pending[i]=at;
        sizes[i]=longer?U32(extend(at+4,d)-at):3;
        ++row.hits;row.bytes+=sizes[i];
    };
    auto settle=[&](const BYTE* next,const BYTE* after){
        for(int i=0;i<4;++i)if(pending[i]){
            auto& row=record[0][i];
            auto limit=pending[i]+sizes[i];
            if(next<limit){
                ++row.conflicts;
                row.blocked+=after-next;
                row.gap0+=next==anchor;
                row.gap1+=next==anchor+1;
            }else row.freeBytes+=sizes[i];
            pending[i]=nullptr;
        }
    };
''')
before('#ifdef MISS_AUDIT\n            trace.fail();',r'''            if constexpr(initial){
                track(0,p+1,r0,false);
                track(1,p+2,r0,false);
            }
''')
before('        localRoute.emit(','''        settle(start,stop);
''')
before('    }\ndone:\n',r'''        if(end-cursor>=12){
            track(2,cursor,r1,false);
            if(r2!=r1 && r2!=r0)track(3,cursor,r2,true);
        }
''')
before('    localRoute.finish(','''    settle(end,end);
''')
f.write_bytes(s.encode())
