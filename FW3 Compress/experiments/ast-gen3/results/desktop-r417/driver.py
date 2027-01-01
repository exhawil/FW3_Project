from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
base=lab.parent/'desktop-r383'
runpy.run_path(str(base/'chosen.py'))
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
main=(dst/'chosen.cpp').read_text()
