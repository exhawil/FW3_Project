from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab/'candidate.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
def edit(old,new):
    global s
    assert s.count(old)==1,old
    s=s.replace(old,new)
edit('#include <mutex>','#include <mutex>\n#include <cstdio>\n#include <cstdlib>')
edit('const auto limit=workers>=4?', '''const int arm=std::atoi(std::getenv("AST_TRIAL"));
    using Clock=std::chrono::steady_clock;
    const auto t0=Clock::now();
    auto us=[&]{return std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-t0).count();};
    struct Trace { size_t id; U offset,bytes; long long start=0,ready=0,end=0; };
    std::vector<Trace> trace;
    const auto limit=arm==210 && workers>=4?''')
edit('        io::dispatch(pieces.size()', '''        auto base=trace.size();
        for(auto& piece:pieces)trace.push_back({piece.s.id,piece.s.offset,piece.s.length});
        io::dispatch(pieces.size()''')
edit('                const auto& [s,owner]', '''                auto& r=trace[base+index];
                r.start=us();
                const auto& [s,owner]''')
edit('                    owner->file->read(','''                    r.ready=us();
                    owner->file->read(''')
edit('                    if(s.length)file->read(','''                    r.ready=us();
                    if(s.length)file->read(''')
edit('                    if(s.last)file->close();','                    r.end=us();if(s.last)file->close();')
edit('                    owner->file->read(s.offset,data.subspan(s.start,s.length));','                    owner->file->read(s.offset,data.subspan(s.start,s.length));r.end=us();')
edit('    input.complete();','''    auto log=std::fopen(std::getenv("AST_METERS"),"a");
    require(log!=nullptr);
    for(auto& r:trace)
        std::fprintf(log,"%s,%d,%zu,%llu,%llu,%llu,%lld,%lld,%lld\\n",std::getenv("AST_CASE"),arm,
            r.id,(unsigned long long)tree.entries[r.id].size,(unsigned long long)r.offset,
            (unsigned long long)r.bytes,r.start,r.ready,r.end);
    std::fclose(log);
    input.complete();''')
p.write_text(s)
