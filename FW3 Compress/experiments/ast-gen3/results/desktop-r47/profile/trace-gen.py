from pathlib import Path
import sys,shutil
src,out=map(Path,sys.argv[1:])
out.mkdir()
for f in src.glob('*.hpp'):shutil.copyfile(f,out/f.name)
def edit(name,edits):
    text=(src/name).read_text(encoding='utf8')
    for before,after in edits:
        assert text.count(before)==1,before
        text=text.replace(before,after)
    (out/name).write_bytes(text.encode())
edit("stream.hpp",[
("namespace ast3 {",'''#include <cstdio>
#include <chrono>
namespace ast3 {
using PC=std::chrono::steady_clock;
inline double nowms(){
    static auto z=PC::now();
    return std::chrono::duration<double,std::milli>(PC::now()-z).count();
}
struct Metrics{double read,plan,scan,pack,waitWrite,waitRead,all;size_t in,links,out;};
inline Metrics times[16]{};
inline size_t indexTime=0;'''),
('Counts local;', 'Counts local;double read,plan,scan;'),
('if(!g->raw)g->raw=', 'auto t=nowms();if(!g->raw)g->raw='),
('g->local={};','g->read=nowms()-t;t=nowms();g->local={};'),
('if(!prepare)return;','g->plan=nowms()-t;g->scan=0;t=nowms();if(!prepare)return;'),
('jobs=jobs.subspan(range.size());','jobs=jobs.subspan(range.size());g->scan=nowms()-t;'),
('std::future<void> next;', '''need(indexTime<16);
        auto& r=times[indexTime++];
        auto start=nowms();r.in=n;
        r.read=current->read;r.plan=current->plan;r.scan=current->scan;
        std::future<void> next;'''),
('packetsOut.bind(batch.jobs);','auto t=nowms();packetsOut.bind(batch.jobs);'),
('first=false;', 'r.pack=nowms()-t;first=false;'),
('++stats.links;', '++r.links;++stats.links;'),
('dst.write({info.data(),12+4*batch.count});','r.waitWrite=nowms()-t;dst.write({info.data(),12+4*batch.count});'),
('tag=batch.stamp(tag);put','for(auto& j:batch.jobs)r.out+=j.length;t=nowms();tag=batch.stamp(tag);put'),
('if(left){next.get();std::swap(current,spare);}', 't=nowms();if(left){next.get();std::swap(current,spare);}r.waitRead=nowms()-t;r.all=nowms()-start;')
])
edit('main.cpp',[
('need(argc==4);','need(argc==4);nowms();'),
('dst.commit(dest);','''auto start=nowms();dst.commit(dest);auto done=nowms();
    if(indexTime){
        auto f=fopen("cost.csv","a");need(f!=nullptr);
        for(size_t i=0;i<indexTime;++i){
            auto& r=times[i];
            fprintf(f,"%zu,%zu,%zu,%zu,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f\\n",
                i,r.in,r.links,r.out,r.read,r.plan,r.scan,r.pack,r.waitWrite,r.waitRead,r.all,done-start,done);
        }
        fclose(f);
    }''')])
edit('io-pairs.cpp',[
('for(int t=-1;t<4;++t)for(int k=0;k<2;++k)','for(int t=-1;t<2;++t)for(int k=0;k<1;++k)'),
('int arm=k^(std::max(t,0)&1);','int arm=0;')])
