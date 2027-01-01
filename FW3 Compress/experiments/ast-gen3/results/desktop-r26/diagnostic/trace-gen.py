"""Generate trace builds from a pristine lab snapshot. Use an empty work directory."""
from pathlib import Path
import sys,shutil
src,out=map(Path,sys.argv[1:])
out.mkdir()
for f in src.glob('*.hpp'):
    shutil.copyfile(f,out/f.name)
def edit(file,edits):
    text=(src/file).read_text(encoding='utf8')
    for needle,change in edits:
        assert text.count(needle)==1,needle
        text=text.replace(needle,change)
    (out/file).write_text(text,encoding='utf8')
edit('schedule.hpp',[
('namespace ast3 {','''#include <chrono>
#include <cstdio>
namespace ast3 {
using Tick=std::chrono::steady_clock;
static double stamp(){
    static auto zero=Tick::now();
    return std::chrono::duration<double,std::milli>(Tick::now()-zero).count();
}
struct Trace {
    double start,read,decoded,joined,writing,written;
    size_t links;
};
static Trace trace[64]{};
static size_t groups=0;
'''),
('size_t releaseAt=0;', 'size_t releaseAt=0; double gateMs=0,decodeMs=0,finishMs=0;'),
('if(writer)writer->wait(j.releaseAt);','auto a=stamp();if(writer)writer->wait(j.releaseAt);auto b=stamp();'),
('if(linked)finish(order[k],0);','auto c=stamp();if(linked)finish(order[k],0);j.gateMs=b-a;j.decodeMs=c-b;j.finishMs=stamp()-c;')])
edit('stream.hpp',[
('batch.count=fetch<U>(src);','need(groups<64);auto& t=trace[groups++];t.start=stamp();batch.count=fetch<U>(src);'),
('pool.run(batch.jobs,Islands,false,pending.valid()?&fence:nullptr);','''t.read=stamp();
        pool.run(batch.jobs,Islands,false,pending.valid()?&fence:nullptr);
        t.decoded=stamp();'''),
('for(size_t i=0;i<batch.count;++i)if(batch.codes[i]&alias){','''t.joined=stamp();
        double gate=0,dec=0,finish=0;
        for(auto& j:batch.jobs){
            gate+=j.gateMs;dec+=j.decodeMs;finish+=j.finishMs;t.links+=j.wire()[11]>=Linked;
        }
        fprintf(logfile,"%zu,%zu,%zu,%.4f,%.4f,%.4f,",groups,n,t.links,gate,dec,finish);
        for(size_t i=0;i<batch.count;++i)if(batch.codes[i]&alias){'''),
('[&dst,&fence,n,b=buf]{','[&dst,&fence,n,b=buf,&t]{t.writing=stamp();'),
('}else dst.write({buf,n});','''}else {t.writing=stamp();dst.write({buf,n});t.written=stamp();}'''),
('else for(size_t i=0;i<n;){','else for(size_t i=0;i<n;){'),
('}catch(...){fence.publish(SIZE_MAX);throw;}\n            });','t.written=stamp();}catch(...){fence.publish(SIZE_MAX);throw;}\n            });'),
('left-=n;\n        if(left){','''fprintf(logfile,"%.4f,%.4f,%.4f,%.4f\\n",t.start,t.read,t.decoded,t.joined);
        left-=n;
        if(left){'''),
('namespace ast3 {','namespace ast3 { static FILE* logfile=nullptr;')])
edit('main.cpp',[
('    struct Request {','    static inline size_t writes=0,immediate=0,queuedBefore=0;static inline double spent=0;\n    struct Request {'),
('if constexpr(std::is_const_v<T>)ok=WriteFile(h,data.data(),DWORD(data.size()),nullptr,&op);','''if constexpr(std::is_const_v<T>){
                auto start=stamp();
                ok=WriteFile(h,data.data(),DWORD(data.size()),nullptr,&op);
                auto error=GetLastError();
                spent+=stamp()-start;++writes;immediate+=!!ok;
                SetLastError(error);
            }'''),
('queue[(i/step)%queue.size()].issue','for(auto& slot:queue)queuedBefore+=slot.busy && !HasOverlappedIoCompleted(&slot.op);queue[(i/step)%queue.size()].issue'),
('printf("bytes=','if(logfile){ auto w=fopen("calls.csv","a");need(w);fprintf(w,"%zu,%zu,%zu,%.5f\\\\n",File::writes,File::immediate,File::queuedBefore,File::spent);fclose(w);}\n    printf("bytes='),
('need(argc==4);','need(argc==4);stamp();'),
('auto stats=op==','if(op==L"unpack"){logfile=fopen("groups.csv","ab");need(logfile!=nullptr);}auto stats=op=='),
('dst.commit(dest);','''auto before=stamp();dst.commit(dest);auto end=stamp();
    if(logfile){
        fclose(logfile);
        auto log=fopen("write.csv","ab");need(log!=nullptr);
        for(size_t i=0;i<groups;++i)fprintf(log,"%zu,%.4f,%.4f,%.4f,%.4f\\n",i+1,trace[i].writing,trace[i].written,before,end);
        fclose(log);
    }''')])
edit('io-pairs.cpp',[
('for(int t=-1;t<4;++t)for(int k=0;k<2;++k)','for(int t=-1;t<2;++t)for(int k=0;k<1;++k)'),
('int arm=k^(std::max(t,0)&1);','int arm=0;')])

