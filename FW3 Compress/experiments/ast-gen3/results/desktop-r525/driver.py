from pathlib import Path
import runpy,sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r461/compact.py'))
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
main=(dst/'compact.cpp').read_text()
main=main.replace('need(arm<=1);team.compactRank=arm!=0;', 'need(arm<=9);api.variant=arm;')
main=main[:main.index('        if(expected.empty())')]+main[main.index('        PROCESS_MEMORY_COUNTERS'):]
patch('route-run.hpp','bool history=false;', 'bool history=false;\n    U variant=0;')
