from pathlib import Path
import runpy,sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r525/chosen.py'))
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
main=(dst/'chosen.cpp').read_text()
main=main.replace('need(arm<=1);api.strata=arm!=0;', 'need(arm<=9);api.variant=arm;')
patch('route-run.hpp','bool strata=true;', 'bool strata=true;\n    U variant=0;')
