from pathlib import Path
import sys,subprocess
lab=Path(__file__).resolve().parent
out=Path(sys.argv[1])
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r157/candidate.py'),str(out)],check=True)
p=out/'stream'/'schedule.hpp'
s=p.read_text()
def edit(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new)
edit('struct WriteFence {','''inline long long probeNow(){
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
struct WriteFence {
    mutable std::atomic<long long> stalled{0},longest{0},events{0};''')
edit('        while(n<end){','''        if(n>=end)return;
        auto enter=probeNow();
        while(n<end){''')
edit('            n=through.load(std::memory_order_acquire);\n        }','''            n=through.load(std::memory_order_acquire);
        }
        auto delay=probeNow()-enter,prior=longest.load();
        while(prior<delay && !longest.compare_exchange_weak(prior,delay)){}
        stalled+=delay;++events;''')
p.write_text('#include <chrono>\n#include <cstdio>\n#include <cstdlib>\n'+s)
p=out/'stream'/'stream.hpp'
s=p.read_text()
edit('constexpr size_t extra=2*frame,split=groupBytes-extra;', '''int arm=std::atoi(std::getenv("AST_TRIAL"));
    const size_t extra=arm==173?6*frame:2*frame,split=groupBytes-extra;
    const size_t stride=arm==171?frame:arm==172?4*frame:2*frame;
    long long read=0,run=0,join=0,write=0,late=0,finish=0,first=0;
    int banks=0;
    const auto epoch=probeNow();''')
edit('        batch.count=fetch<U>(src);','''        auto t0=probeNow();
        batch.count=fetch<U>(src);''')
edit('        pool.run(batch.jobs,Islands,false,pending.valid()?&fence:nullptr);','''        banks+=!!tail;
        auto t1=probeNow();read+=t1-t0;
        pool.run(batch.jobs,Islands,false,pending.valid()?&fence:nullptr);
        auto t2=probeNow();run+=t2-t1;
        if(!first)first=t2-epoch;''')
edit('        if(pending.valid())pending.get();\n        for(size_t i=0;i<batch.count;', '''        if(pending.valid()){
            pending.get();
            join+=probeNow()-t2;late+=std::max(0LL,t2-finish);
        }
        for(size_t i=0;i<batch.count;''')
edit('[&dst,&fence,n,b=buf,tail]{','''[&dst,&fence,n,b=buf,tail,split,stride,&write,&finish]{
                auto begin=probeNow();''')
edit('auto chunk=std::min(2*frame,n-i);\n                        dst.write({tail && i==split?tail:b+i,chunk});','''auto chunk=std::min(stride,(tail && i<split?split:n)-i);
                        dst.write({tail && i>=split?tail+(i-split):b+i,chunk});''')
edit('                }catch(...){fence.publish(SIZE_MAX);throw;}\n            });\n        }else if(tail){','''                    finish=probeNow();write+=finish-begin;
                }catch(...){fence.publish(SIZE_MAX);throw;}
            });
        }else if(tail){''')
edit('        }else dst.write({buf,n});','''        }else {
            auto start=probeNow();dst.write({buf,n});finish=probeNow()-start;
        }''')
edit('    need(fetch<uint64_t>(src)==~tag && !src.left());','''    need(fetch<uint64_t>(src)==~tag && !src.left());
    if constexpr(!directOut){
        auto f=std::fopen("trace.csv","wb");need(f!=nullptr);
        std::fprintf(f,"%d,%d,%zu,%lld,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f",
          arm,banks,stats.jobs,fence.events.load(),fence.stalled.load()/1e6,fence.longest.load()/1e6,
          first/1e6,read/1e6,run/1e6,join/1e6,write/1e6,late/1e6,finish/1e6,(probeNow()-epoch)/1e6);
        std::fclose(f);
    }''')
p.write_text(s)
