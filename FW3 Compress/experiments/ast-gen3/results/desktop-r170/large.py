from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab/'make.py'),str(out)],check=True)
def change(name,*edits):
    p=out/name
    s=p.read_text()
    for old,new in edits:
        assert s.count(old)==1,old
        s=s.replace(old,new)
    p.write_text(s)
change('stream_api.hpp',('using Scatter=std::function<void(View)>;','''using Progress=std::function<void(size_t)>;
using Scatter=std::function<void(View,const Progress&)>;'''))
change('stream.cpp',('const Scatter& write;','''const Scatter& sink;
    void write(View v)const{sink(v,{});}
    void write(View v,const Progress& release)const{sink(v,release);}'''),
    ('scatter({output.get(),size_t(raw)});','scatter({output.get(),size_t(raw)},{});'))
change('stream/stream.hpp',
 ('arm==171?frame:arm==172?4*frame:2*frame','arm>=174?groupBytes:2*frame'),
 ('dst.write({tail && i>=split?tail+(i-split):b+i,chunk});','''View data{tail && i>=split?tail+(i-split):b+i,chunk};
                        if constexpr(requires{dst.write(data,[](size_t){});})
                            dst.write(data,[&](size_t end){fence.publish(i+end);});
                        else dst.write(data);'''))
change('archive.cpp',('#include "dispatch.hpp"','#include "dispatch.hpp"\n#include <cstdlib>'),
 ('auto scatter=[&](View data){','''const int strategy=std::atoi(std::getenv("AST_TRIAL"));
    auto scatter=[&](View data,const Progress& release){'''),
 ('            sink(s.id,s.offset,data.subspan(s.start,s.length),s.last,plan);','''            // Only the leading nonempty file may release a prefix.
            // All other file owners join before the range is returned.
            if(release && strategy>=175 && s.start==0 && s.length){
                const U step=strategy==176?4u<<20:8u<<20;
                for(U p=0;p<s.length;){
                    auto count=std::min(step,s.length-p);
                    sink(s.id,s.offset+p,data.subspan(p,count),s.last && p+count==s.length,plan);
                    p+=count;
                    release(p);
                }
            }else sink(s.id,s.offset,data.subspan(s.start,s.length),s.last,plan);'''),
 ('if(!h.raw)scatter({});','if(!h.raw)scatter({},{});'))
