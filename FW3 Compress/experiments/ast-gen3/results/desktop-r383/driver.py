from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r329/selected.py'))
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
main=(dst/'selected.cpp').read_text()
main=main.replace('need(arm<=1);api.predict=api.word=true;api.fringe=arm!=0;', 'api.predict=api.word=api.fringe=true;')
