from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r193/budget.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
def edit(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new)
edit('#include <future>','#include <future>\n#include <cstdio>\n#include <cstdlib>')
edit('    auto acquire=[&]', '''    const int arm=std::atoi(std::getenv("AST_TRIAL"));
    using Clock=std::chrono::steady_clock;
    auto t0=Clock::now();
    auto us=[&]{return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-t0).count();};
    struct Record {long long opened=0,ready=0,ver=0,closed=0,asked=0,taken=0,reopen=0,check=0,direct=0,read=0,finish=0;};
    std::vector<Record> rec(tree.entries.size());
    auto acquire=[&]''')
edit('const bool compact=files>quota;', 'const bool compact=arm!=192 && files>quota;')
edit('                        try{\n                            if(!compact)', '''                        auto& r=rec[id];r.opened=us();
                        try{
                            if(!compact)''')
edit('auto file=acquire(id);\n                            // Cut','auto file=acquire(id);r.ready=us();\n                            // Cut')
edit('slot.version=file->version();','slot.version=file->version();r.ver=us()-r.ready;')
edit('                                file->close();','                                file->close();r.closed=us()-r.ready-r.ver;')
edit('                        slot.state.store(2','                        if(!r.ready)r.ready=us();\n                        slot.state.store(2')
edit('    auto take=[&](size_t id){','''    auto take=[&](size_t id){
        auto& r=rec[id];r.asked=us();''')
edit('                if(slot.file)return','                r.taken=us();if(slot.file)return')
edit('                if(file->version()!=','                r.reopen=us()-r.taken;\n                if(file->version()!=')
edit('                return file;\n            }\n        }\n        return acquire(id);','''                r.check=us()-r.taken-r.reopen;return file;
            }
        }
        auto file=acquire(id);
        r.direct=us()-r.asked;
        return file;''')
edit('            require(file && file->size()', '            auto start=us();require(file && file->size()')
edit('            else open=std::move(file);','''            else open=std::move(file);
            rec[s.id].finish=us();
            rec[s.id].read+=rec[s.id].finish-start;''')
edit('    input.complete();','''    auto elapsed=us();
    auto log=std::fopen(std::getenv("AST_METERS"),"a");
    require(log!=nullptr);
    for(size_t i=0;i<rec.size();++i){
        auto& r=rec[i];
        if(!tree.entries[i].directory)
            std::fprintf(log,"%s,%d,%zu,%llu,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld,%lld\\n",
                std::getenv("AST_CASE"),arm,i,(unsigned long long)tree.entries[i].size,r.opened,r.ready,r.ver,r.closed,r.asked,r.taken,r.reopen,r.check,r.direct,r.read,r.finish,elapsed);
    }
    std::fclose(log);
    input.complete();''')
p.write_text(s)
