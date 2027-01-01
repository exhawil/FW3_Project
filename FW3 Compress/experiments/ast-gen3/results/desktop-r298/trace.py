from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'fast.py').read_text())
patch('schedule.hpp','struct Job {','''struct alignas(64) Sample {
    int64_t enter,leave;
    size_t raw,packed,kind,id;
    static int64_t now(){return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
};
inline Sample timing[2][64];inline int64_t epoch;
struct Job {''')
patch('schedule.hpp','#include "engine.hpp"','#include "engine.hpp"\n#include <chrono>')
patch('schedule.hpp','            auto& j=jobs[order[k]];','''            auto& j=jobs[order[k]];
            need(order[k]<64);auto& tick=timing[write][order[k]];
            tick.enter=Sample::now()-epoch;
            tick.id=id;''')
patch('schedule.hpp','                if(linked)finish(order[k],0);','''                if(linked)finish(order[k],0);''')
patch('schedule.hpp','''                if(linked)finish(order[k],0);
            }''','''                if(linked)finish(order[k],0);
            }
            tick.leave=Sample::now()-epoch;tick.raw=write?j.raw.size():j.restored.size();
            tick.packed=j.length;tick.kind=j.wire()[11];''')
s=(dst/'fast.cpp').read_text().replace('        auto a=Clock::now();','''        std::memset(timing,0,sizeof(timing));epoch=Sample::now();
        auto a=Clock::now();''').replace('        auto c=Clock::now();','''        epoch=Sample::now();
        auto c=Clock::now();''')
s=s.replace('        PROCESS_MEMORY_COUNTERS mem{};', '''        if(i>=0){
            auto name=std::wstring(argv[1])+L"-times.csv";
            auto f=_wfopen(name.c_str(),L"a");need(f!=nullptr);
            for(U enc=0;enc<=1;enc++)for(U j=0;j<64;j++){
                auto& t=timing[enc][j];if(!t.leave)continue;
                fprintf(f,"%d,%u,%u,%u,%zu,%zu,%zu,%zu,%lld,%lld\\n",i,arm,enc,j,t.id,t.raw,t.packed,t.kind,t.enter,t.leave);
            }
            fclose(f);
        }
        PROCESS_MEMORY_COUNTERS mem{};''')
(dst/'trace.cpp').write_text(s)
