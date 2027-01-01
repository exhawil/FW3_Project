from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
base=lab.parent/'desktop-r417'
runpy.run_path(str(base/'selected.py'))
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
main=(dst/'selected.cpp').read_text()
main=main.replace('need(arm<=1);team.parallelScout=arm!=0;', 'need(arm<=9);team.variant=arm;')
patch('schedule.hpp','    bool parallelScout=true;', '    U variant=0;\n    bool parallelScout=true;')
assert 'team.variant' in main
