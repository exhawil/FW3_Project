from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1]);lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r212/candidate.py'),str(out)],check=True)
p=out/'stream/stream.hpp'
s=p.read_text()
def edit(a,b):
    global s
    assert s.count(a)==1,a
    s=s.replace(a,b)
edit('    struct InputGroup {','''    std::atomic<bool> demand{false};
    struct InputGroup {
        bool prepared=false;''')
edit('        if(!prepare)return;','''        g->prepared=prepare && !demand.load(std::memory_order_acquire);
        if(!g->prepared)return;''')
edit('            readDone.store(false','''            demand.store(false,std::memory_order_relaxed);
            readDone.store(false''')
edit('else pool.run(batch.jobs,first?Full4:Prepared,true,pending.valid()?&fence:nullptr);','''else pool.run(batch.jobs,current->prepared?Prepared:Full4,true,pending.valid()?&fence:nullptr);
        demand.store(true,std::memory_order_release);''')
edit('prepare && !demand.load(std::memory_order_acquire)', 'prepare && (!active || !demand.load(std::memory_order_acquire))')
edit('    std::atomic<bool> demand', '    bool active=std::getenv("AST_TRIAL") && std::atoi(std::getenv("AST_TRIAL"))==251;\n    std::atomic<bool> demand')
edit('#include <future>','#include <future>\n#include <cstdio>\n#include <cstdlib>\n#include <chrono>')
edit('    struct InputGroup {','''    using C=std::chrono::steady_clock;
    auto base=C::now();
    auto tick=[&](){return std::chrono::duration_cast<std::chrono::microseconds>(C::now()-base).count();};
    struct Event{long long load,read,plan,ready,start,encode,end,wait,write,sent;size_t jobs,scans,prep;};
    std::vector<Event> ev((src.left()+groupBytes-1)/groupBytes);
    size_t idx=0;
    struct InputGroup {
        Event* e=nullptr;''')
edit('        constexpr bool resident=requires{src.borrow(n);};','''        auto& m=*g->e;
        m.load=tick();
        constexpr bool resident=requires{src.borrow(n);};''')
edit('        readDone.store(true','        m.read=tick();\n        readDone.store(true')
edit('        g->prepared=','        m.plan=tick();m.jobs=g->batch.jobs.size();\n        g->prepared=')
edit('        if(!g->prepared)return;','''        m.prep=g->prepared;
        if(!g->prepared){m.ready=tick();return;}''')
edit('if(scanGroup(range,Full4))scout.scan','if(scanGroup(range,Full4))++m.scans,scout.scan')
edit('    };\n    if(left)load(current','''        m.ready=tick();
    };
    if(left)current->e=&ev[0];
    if(left)load(current''')
edit('        std::future<void> next;','        auto& event=ev[idx];event.start=tick();\n        std::future<void> next;')
edit('            demand.store(false','            spare->e=&ev[idx+1];\n            demand.store(false')
edit('        packetsOut.bind(batch.jobs,phase);','        packetsOut.bind(batch.jobs,phase);event.encode=tick();')
edit('        demand.store(true','        event.end=tick();\n        demand.store(true')
s=s.replace('        if(pending.valid())pending.get();','        event.wait=tick();if(pending.valid())pending.get();event.write=tick();',1)
edit('[send,&fence,packets,count]{','[send,&fence,packets,count,&event]{')
edit('                fence.publish(SIZE_MAX);\n            });','                event.sent=tick();fence.publish(SIZE_MAX);\n            });')
edit('[send,&fence,packets,count,&event]','[send,&fence,packets,count,&event,&tick]')
edit('            std::swap(current,spare);\n        }\n    }\n    emit(dst,~tag);','''            std::swap(current,spare);
        }else event.sent=tick();
        ++idx;
    }
    emit(dst,~tag);
    if(auto path=std::getenv("AST_METERS"))if(auto f=std::fopen(path,"a")){
        for(size_t i=0;i<idx;++i){
            auto& x=ev[i];
            std::fprintf(f,"%s,%zu,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%zu,%zu,%zu\\n",std::getenv("AST_CASE"),i,x.load,x.read,x.plan,x.ready,x.start,x.encode,x.end,x.wait,x.write,x.sent,x.jobs,x.scans,x.prep);
        }
        std::fclose(f);
    }''')
p.write_text(s)
