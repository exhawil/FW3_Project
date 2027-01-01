from pathlib import Path
import sys,subprocess,shutil
root=Path(__file__).resolve().parent
gen=root.parents[3]/'AST/Gen3'
out=Path(sys.argv[1])/'stream154'
out.mkdir(exist_ok=True)
subprocess.run([sys.executable,str(root/'generate.py'),str(out)],check=True)
for f in (gen/'stream').glob('*.hpp'):
    s=f.read_text()
    if f.name=='sparse.hpp':
        s=s.replace('../experiments/ast-research/',(gen/'experiments/ast-research').as_posix()+'/')
    (out/f.name).write_text(s)
def change(file,a,b):
    f=out/file
    s=f.read_text()
    assert s.count(a)==1,a
    f.write_text(s.replace(a,b))
s=(root/'split.hpp').read_text().replace('#include "route-run.hpp"','')
(out/'split.hpp').write_text(s)
change('split.hpp','bool parallel){','Out predicted,const B** landed){')
change('split.hpp','''    if(flat::dispatch<true>(parallel?210:211,x,body.data(),digest,{table.data(),x.data()}))
        return direct(wire,U(x.size()),digest);''','''    if(!predicted.empty()){
        need(landed && predicted.size()==x.size());
        if(flat::transfer<true,2>(x,predicted.data(),digest,{table.data(),x.data()})){
            *landed=predicted.data();
            return direct(wire,U(x.size()),digest);
        }
    }else if(flat::transfer<true,4>(x,body.data(),digest,{table.data(),x.data()}))
        return direct(wire,U(x.size()),digest);''')
change('route-run.hpp','#include "sparse.hpp"','#include "sparse.hpp"\n#include "split.hpp"')
change('route-run.hpp','struct RouteBase {','''inline bool splitActive=false;
struct RouteBase {
    bool fast(View x)const{return splitActive && chooseProfile(x,4)==42;}
    size_t sparsePacket(View x,Out wire,Out predicted,const B** landed){
        return sparse::splitFrame(x,wire,slots,predicted,landed);
    }
    bool splitRead(View wire,Out y){
        if(wire.size()<header || wire[11]!=sparse::Split)return false;
        sparse::restoreSplit(wire,y);
        return true;
    }''')
change('engine.hpp','                need(skip && writable.empty());','''                need(skip && writable.empty());
                if(base.fast(x))return base.sparsePacket(x,wire,predicted,landed);''')
change('engine.hpp','    void decode(View wire,Out y){','''    void decode(View wire,Out y){
        if(base.splitRead(wire,y))return;''')
change('schedule.hpp','tag==Short','tag==Short || tag==10')
s=(root.parent/'desktop-r144/system.cpp').read_text()
s=s[s.index('    Vec raw,packed;'):s.index('    auto dll=')]
(out/'system.inc').write_text(s)
