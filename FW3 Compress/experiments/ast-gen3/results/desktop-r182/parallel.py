from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab.parent/'desktop-r157/candidate.py'),str(out)],check=True)
def change(name,*edits):
    p=out/name
    s=p.read_text()
    for old,new in edits:
        assert s.count(old)==1,old
        s=s.replace(old,new)
    p.write_text(s)
change('archive.cpp',('io::File in(path,io::File::Mode::read);',
    'io::File in(path,sink && workers>=2?io::File::Mode::parallel_read:io::File::Mode::read);'))
change('stream.cpp',
    ('#include "stream_api.hpp"','#include "stream_api.hpp"\n#include "dispatch.hpp"'),
    ('    U pos,end;','''    U pos,end;
    unsigned workers;
    void packets(std::span<Buffer> dst,std::span<size_t> sizes){
        ast3::need(dst.size()==sizes.size() && dst.size()<=ast3::slots);
        std::array<U,ast3::slots> where;
        auto next=pos;
        for(size_t i=0;i<dst.size();++i){
            ast3::need(sizes[i]<=dst[i].size() && sizes[i]<=end-next);
            where[i]=next;
            dst[i]=dst[i].first(sizes[i]);
            next+=sizes[i];
        }
        // One buffer owner per packet. Complete all requests before the
        // group can be verified or any buffer reused, including on errors.
        auto lanes=std::min({workers,4u,1u+unsigned((next-pos)/(4u<<20))});
        if(lanes<2 || dst.size()<2){
            for(size_t i=0;i<dst.size();++i)file.read(where[i],dst[i]);
        }else{
            ast::io::dispatch(dst.size(),lanes,1,4,[&]{
                return [&](size_t i){file.read(where[i],dst[i]);};
            });
        }
        pos=next;
    }'''),
    ('PacketStream in{file,start,end};','PacketStream in{file,start,end,workers};'))
