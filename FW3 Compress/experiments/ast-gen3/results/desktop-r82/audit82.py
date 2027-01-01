from pathlib import Path
import sys
p=Path(sys.argv[1])
head=r'''
#include <intrin.h>
namespace attemptMeter {
struct Row {
    unsigned long long probes, samples, ticks, baseline, bytes, back, interval, far;
};
static thread_local Row totals[3][2][4];
static thread_local unsigned stream;
inline unsigned long long now(){
    _mm_lfence();auto t=__rdtsc();_mm_lfence();return t;
}
extern "C" __declspec(dllexport) void getAttempts(unsigned long long* out){
    static_assert(sizeof totals==3*2*4*8*8);
    std::memcpy(out,totals,sizeof totals);
    std::memset(totals,0,sizeof totals);
}
}
'''
f=p/'slot.hpp'
s=f.read_text()
assert s.count('#include <bit>')==1
f.write_bytes(s.replace('#include <bit>','#include <bit>\n#include <cstring>\n'+head).encode())
f=p/'scout.inc'
s=f.read_text()
s=s.replace('auto attempt=[&]', 'auto coreAttempt=[&]')
marker='    while(end-cursor>=12){'
assert s.count(marker)==1
s=s.replace(marker,r'''
    auto attempt=[&]<bool initial,bool select>(const BYTE* p){
        bool sample=(++attemptMeter::stream%509)==0;
        auto old=r0;
        unsigned long long a=0,b=0;
        if(sample){a=attemptMeter::now();b=attemptMeter::now();}
        bool ok=coreAttempt.template operator()<initial,select>(p);
        auto t=sample?attemptMeter::now():0;
        unsigned kind=!ok?0:(r0==old && U32(MEM_readLE64(p)>>16)==MEM_read32(p+2-old)
                                    && old<=U32(p-frame)+3-lower)?1:start<=p?2:3;
        auto& q=attemptMeter::totals[experiment==420?2:experiment==650?1:0][!initial][kind];
        ++q.probes;
        if(sample){++q.samples;q.ticks+=t-b;q.baseline+=b-a;}
        if(ok){
            q.bytes+=stop-start;
            if(start<p)q.back+=p-start;
            q.far+=distance>131072;
        }
        q.interval+=p-anchor;
        return ok;
    };
'''+marker)
s=s.replace('r0==old && U32(MEM_readLE64(p)>>16)==MEM_read32(p+2-old)\n                                    && old<=U32(p-frame)+3-lower','old<=U32(p-frame)+3-lower && U32(MEM_readLE64(p)>>16)==MEM_read32(p+2-old)')
f.write_bytes(s.encode())
