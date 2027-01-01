from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
if not (dst/'route-run.hpp').exists():
    runpy.run_path(str(lab/'reference.py'))
p=dst/'route-run.hpp'
s=p.read_text()
at='        if(!file)return;'
assert s.count(at)==1
p.write_text(s.replace(at,at+'''
        if(!pack && multi){
            active.unpack=(Api::Fn)GetProcAddress(active.mod,"AstUnpackParallel");
            need(active.unpack);
        }'''))
