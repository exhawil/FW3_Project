"""Make a private instrumented build of the file packer in a new scratch directory."""
import sys
from pathlib import Path
src=Path(__file__).resolve().parent
out=Path(sys.argv[1])
out.mkdir()
def stage(name,changes=()):
    t=(src/name).read_text(encoding='utf8')
    for a,b in changes:
        if t.count(a)!=1:raise ValueError((name,a,t.count(a)))
        t=t.replace(a,b)
    (out/name).write_text(t.replace('"../ast-research/','"'+(src.parent/'ast-research').as_posix()+'/'),encoding='utf8')
for path in src.glob('*.hpp'):
    if path.name not in ('schedule.hpp','stream.hpp'):stage(path.name)
stage('schedule.hpp',[
('namespace ast3 {',r'''#include <chrono>
#include <cstdio>
namespace ast3 {
namespace timeline {
using Clock=std::chrono::steady_clock;
static auto epoch=Clock::now();
static double now(){return std::chrono::duration<double,std::milli>(Clock::now()-epoch).count();}
static uint64_t cycles(){ULONG64 x=0;need(QueryThreadCycleTime(GetCurrentThread(),&x));return x;}
struct alignas(64) Work{
    double start,gate,go,done;uint64_t ticks;size_t n,bytes,release;
};
struct alignas(64) Trace{
    double read,loaded,ready,start,encoded,aligned,join,submitted,advance,writing,written,io;
    size_t count,calls,staged,moved;
    Work w[48];
};
static Trace rows[64]{};
static size_t current=0,writer=0;
static double open,commit;
static void report(unsigned arm){
    FILE* g=std::fopen("groups.csv","a");
    FILE* h=std::fopen("jobs.csv","a");
    need(g && h);
    for(size_t k=0;k<=current;++k){
        auto& t=rows[k];auto pid=GetCurrentProcessId();
        fprintf(g,"%lu,%u,%zu,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%.5f,%zu,%zu,%zu,%zu\n",
          pid,arm,k,open,t.read,t.loaded,t.ready,t.start,t.encoded,t.aligned,t.join,t.submitted,t.advance,t.writing,t.written,t.io,commit,t.count,t.calls,t.staged,t.moved);
        for(size_t i=0;i<t.count;++i){
            auto& w=t.w[i];
            fprintf(h,"%lu,%u,%zu,%zu,%zu,%zu,%zu,%.5f,%.5f,%.5f,%.5f,%llu\n",
              pid,arm,k,i,w.n,w.bytes,w.release,w.start,w.gate,w.go,w.done,(unsigned long long)w.ticks);
        }
    }
    need(!std::fclose(g) && !std::fclose(h));
}
}'''),
('if(mode!=Reference)j.plan=probe(j.raw);','auto& wt=timeline::rows[timeline::current].w[order[k]];wt.start=timeline::now();if(mode!=Reference)j.plan=probe(j.raw);'),
('if(writer && j.releaseAt)writer->wait(j.releaseAt);','wt.gate=timeline::now();if(writer && j.releaseAt)writer->wait(j.releaseAt);wt.go=timeline::now();auto begin=timeline::cycles();'),
('mode>=Islands?&j.skip:nullptr,owned);\n                }','mode>=Islands?&j.skip:nullptr,owned);\n                }wt.ticks=timeline::cycles()-begin;wt.done=timeline::now();wt.n=j.raw.size();wt.bytes=j.length;wt.release=j.releaseAt;')])
stage('stream.hpp',[
('struct InputGroup {','struct InputGroup { size_t index=0;'),
('bool prepare,bool boost){','bool prepare,bool boost){auto& row=timeline::rows[g->index];row.read=timeline::now();'),
('readDone.store(true','row.loaded=timeline::now();readDone.store(true'),
('if(!prepare)return;','if(!prepare){row.ready=timeline::now();return;}'),
('    };\n    if(left)load(current','        row.ready=timeline::now();\n    };\n    if(left)load(current'),
('std::future<void> next;\n        if(left){','''auto index=current->index;timeline::current=index;auto& st=timeline::rows[index];
        std::future<void> next;
        if(left){
            need(index+1<64);spare->index=index+1;'''),
('packetsOut.bind(batch.jobs,phase);','st.start=timeline::now();st.count=batch.jobs.size();packetsOut.bind(batch.jobs,phase);'),
('        if(phase!=SIZE_MAX){','        st.encoded=timeline::now();if(phase!=SIZE_MAX){'),
('pool.realign({shifts.data(),index});','{st.moved=moved;pool.realign({shifts.data(),index});}'),
('        first=false;', '        st.aligned=timeline::now();first=false;'),
('        dst.write({info.data(),','        st.join=timeline::now();timeline::writer=index;dst.write({info.data(),'),
('[send,&fence,packets,count]{','[send,&fence,packets,count,&st]{st.writing=timeline::now();'),
('                fence.publish(SIZE_MAX);\n            });','                st.written=timeline::now();fence.publish(SIZE_MAX);\n            });'),
('}else for(auto& work:batch.jobs)send(checked(work));','}else{st.writing=timeline::now();for(auto& work:batch.jobs)send(checked(work));st.written=timeline::now();}st.submitted=timeline::now();'),
('std::swap(current,spare);','std::swap(current,spare);'),
('    }\n    emit(dst,~tag);','        st.advance=timeline::now();\n    }\n    emit(dst,~tag);')])
stage('main.cpp',[
('DWORD n=0;\n            win(WriteFile','DWORD n=0;auto start=timeline::now();\n            win(WriteFile'),
('need(n && n<=x.size() && (!uncached','auto& row=timeline::rows[timeline::writer];row.io+=timeline::now()-start;++row.calls;need(n && n<=x.size() && (!uncached'),
('std::memcpy(staging+used,x.data(),n);','timeline::rows[timeline::writer].staged+=n;std::memcpy(staging+used,x.data(),n);'),
('auto stats=op==','timeline::open=timeline::now();auto stats=op=='),
('dst.commit(dest);','dst.commit(dest);timeline::commit=timeline::now();if(op==L"pack")timeline::report(ROUTE_FILE);')])
