"""Extend the R75 pack timing build. Usage: python costs.py NEW_FOLDER"""
from pathlib import Path
import sys, subprocess
src=Path(__file__).resolve().parents[2]
out=Path(sys.argv[1])
subprocess.run([sys.executable,src/'trace-pack.py',out],check=True)
def edit(path,subs):
    file=out/path
    text=file.read_text(encoding='utf8')
    for a,b in subs:
        assert text.count(a)==1,(path,a)
        text=text.replace(a,b)
    file.write_bytes(text.encode())
pack='compress' if 'size_t z=compress(residual' in (out/'engine.hpp').read_text() else 'base.pack'
edit('engine.hpp',[
('namespace ast3 {','''#include <chrono>
namespace ast3 {
struct Costs{
    double probe,digest,gaps,route,codec,seal;
    size_t inner,mode,type;
};
inline thread_local Costs cost;
inline double stamp78(){
    return std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
template<class F> auto clock78(double& sum,F call){
    double t=stamp78();
    auto result=call();
    sum+=stamp78()-t;
    return result;
}'''),
('put(p+12,hash(out.subspan(header,bytes),(uint64_t(field)<<32)|raw));',
 'put(p+12,clock78(cost.seal,[&]{return hash(out.subspan(header,bytes),(uint64_t(field)<<32)|raw);}));'),
('const auto digest=hash(x);','const auto digest=clock78(cost.digest,[&]{return hash(x);});auto compactStart=stamp78();'),
('size_t z='+pack+'(residual','cost.gaps=stamp78()-compactStart;size_t z='+pack+'(residual')])
edit('route-run.hpp',[
('U profile=chooseProfile(x,std::min(api.arm,4u));','''U profile=clock78(cost.route,[&]{return chooseProfile(x,std::min(api.arm,4u));});
        cost.mode=profile;cost.inner=x.size();'''),
('return active.pack(x,y);','return clock78(cost.codec,[&]{return active.pack(x,y);});'),
('return sparse::encode<30|128>(x,y,slots,api.parallel);','return clock78(cost.codec,[&]{return sparse::encode<30|128>(x,y,slots,api.parallel);});')])
edit('schedule.hpp',[
('double start,gate,go,done;', 'Costs c;double start,gate,go,done;'),
('wt.start=timeline::now();if(mode!=Reference)j.plan=probe(j.raw);','cost={};wt.start=timeline::now();if(mode!=Reference)j.plan=clock78(cost.probe,[&]{return probe(j.raw);});'),
('wt.release=j.releaseAt;', 'wt.release=j.releaseAt;cost.type=j.wire()[11];wt.c=cost;'),
('%llu\\n",','%llu,%zu,%zu,%zu,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\\n",'),
('(unsigned long long)w.ticks);','(unsigned long long)w.ticks,w.c.type,w.c.mode,w.c.inner,w.c.probe,w.c.digest,w.c.gaps,w.c.route,w.c.codec,w.c.seal);')])
