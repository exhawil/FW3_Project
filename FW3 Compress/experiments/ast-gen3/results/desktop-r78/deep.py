"""Add per-thread readings from a private R63 DLL built with ROUTE_METER and LAB_PHASE."""
from pathlib import Path
import sys,subprocess
d=Path(sys.argv[1])
subprocess.run([sys.executable,Path(__file__).with_name("costs.py"),d],check=True)
def edit(n,edits):
    p=d/n
    s=p.read_text()
    for a,b in edits:
        assert s.count(a)==1,a
        s=s.replace(a,b)
    p.write_bytes(s.encode())
edit('engine.hpp',[('size_t inner,mode,type;', 'size_t inner,mode,type; uint64_t cells[12],phase[10];')])
if 'api.owned(' in (d/'route-run.hpp').read_text():
    edit('route-run.hpp',[
        ('if(profile==74 && !writable.empty()){','auto run=[&]()->size_t{if(profile==74 && !writable.empty()){'),
        ('return clock78(cost.codec,[&]{return active.pack(x,y);});','return active.pack(x,y);};return clock78(cost.codec,run);')])
    call='clock78(cost.codec,run)'
else:
    call='clock78(cost.codec,[&]{return active.pack(x,y);})'
edit('route-run.hpp',[
('return '+call+';','auto z='+call+''';
        using Fn=void(*)(uint64_t*);
        static Fn route=(Fn)GetProcAddress(api.active.mod,"takeRoute");
        static Fn phase=(Fn)GetProcAddress(api.active.mod,"readPhase");
        need(route && phase);route(cost.cells);phase(cost.phase);return z;''')])
edit('schedule.hpp',[
('%.6f\\n",','%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%llu,%llu\\n",'),
('w.c.codec,w.c.seal);','''w.c.codec,w.c.seal,
              w.c.cells[0]*1e-6,w.c.cells[1]*1e-6,w.c.cells[2]*1e-6,w.c.cells[3]*1e-6,w.c.cells[4]*1e-6,w.c.cells[5]*1e-6,
              w.c.phase[4]*1e-6,w.c.phase[5]*1e-6,w.c.phase[7]*1e-6,w.c.phase[8]*1e-6,w.c.cells[6],w.c.cells[7]);''')])
