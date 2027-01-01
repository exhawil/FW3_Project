from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r200/candidate.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
def edit(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new)
edit('#include <future>','#include <future>\n#include <cstdio>\n#include <cstdlib>')
edit('    const auto limit=', '''    using Clock=std::chrono::steady_clock;
    const auto t0=Clock::now();
    auto us=[&]{return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-t0).count();};
    struct Event {long long begin=0,end=0,asked=0,got=0,reopen=0;};
    std::vector<Event> events(tree.entries.size());
    const auto limit=''')
edit('                        try{\n                            if(!compact)', '''                        events[id].begin=us();
                        try{
                            if(!compact)''')
edit('                        slot.state.store(2','                        events[id].end=us();\n                        slot.state.store(2')
edit('    auto take=[&](size_t id){','''    auto take=[&](size_t id){
        auto& r=events[id];
        r.asked=us();''')
edit('                if(slot.file)return','                r.got=us();if(slot.file)return')
edit('                return file;\n            }\n        }\n        return acquire(id);','''                r.reopen=us()-r.got;return file;
            }
        }
        auto file=acquire(id);
        r.got=us();
        return file;''')
edit('    input.complete();','''    auto elapsed=us();
    auto log=std::fopen(std::getenv("AST_METERS"),"a");
    require(log!=nullptr);
    long long total=0,longest=0,late=0,last=0,count=0,first=elapsed;
    for(size_t i=0;i<events.size();++i){
        auto& r=events[i];
        if(tree.entries[i].directory)continue;
        if(tree.entries[i].size>131072){
            std::fprintf(log,"%s,%zu,%llu,%lld,%lld,%lld,%lld,%lld,%lld\\n",
                std::getenv("AST_CASE"),i,(unsigned long long)tree.entries[i].size,r.begin,r.end,r.asked,r.got,r.reopen,elapsed);
        }else{
            ++count;
            total+=r.got-r.asked;late+=r.reopen;
            longest=std::max(longest,r.got-r.asked);
            first=std::min(first,r.asked);
            last=std::max(last,r.got+r.reopen);
        }
    }
    std::fprintf(log,"%s,small,%lld,%lld,%lld,%lld,%lld,%lld,%lld\\n",
        std::getenv("AST_CASE"),count,total,longest,first,last,late,elapsed);
    std::fclose(log);
    input.complete();''')
p.write_text(s)
