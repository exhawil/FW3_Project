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
edit('#include <future>','#include <future>\n#include <cstdlib>')
edit('    auto acquire=[&]', '''    const auto arm=std::atoi(std::getenv("AST_TRIAL"));
    const unsigned stripes=arm==204?2:arm==205?4:arm==206?8:1;
    auto acquire=[&]''')
edit('source(i).get(),io::File::Mode::read','''source(i).get(),
            stripes>1 && workers>=4 && tree.entries[i].size>=(16ull<<20)?
            io::File::Mode::parallel_read:io::File::Mode::read''')
edit('            if(s.length)file->read(s.offset,data.subspan(s.start,s.length));','''            if(s.length>=(16ull<<20) && stripes>1 && workers>=4){
                const size_t n=std::min<U>(std::min(stripes,workers),s.length/(8ull<<20));
                auto width=((s.length+n-1)/n+65535)&~U(65535);
                io::dispatch(n,workers,1,n,[&]{
                    return [&](size_t j){
                        const auto off=j*width;
                        file->read(s.offset+off,data.subspan(s.start+off,std::min(width,s.length-off)));
                    };
                });
            }else if(s.length)file->read(s.offset,data.subspan(s.start,s.length));''')
p.write_text(s)
