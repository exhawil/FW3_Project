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
edit('#include <future>','#include <future>\n#include <cstdlib>')
edit('struct Slice {',(lab/'crew.inc').read_text()+'\nstruct Slice {')
edit('    auto gather=[&](Buffer data){','''    const auto arm=std::atoi(std::getenv("AST_TRIAL"));
    ReadCrew crew;
    if(arm==214 || arm==215)prepare();
    auto gather=[&](Buffer data){''')
edit('''        io::dispatch(pieces.size(),workers,1,32,[&]{
            return [&](size_t index){''','''        auto consume=[&](size_t index){''')
edit('''            };
        });
        for(auto& owner:sharedReads){''','''        };
        if(arm==213 || arm==215)crew.run(pieces.size(),workers,consume);
        else io::dispatch(pieces.size(),workers,1,32,[&]{return consume;});
        for(auto& owner:sharedReads){''')
p.write_text(s)
