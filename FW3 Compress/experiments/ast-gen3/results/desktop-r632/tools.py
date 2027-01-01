from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
d=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab/'prior.py'))
def patch(file,a,b):
    p=d/file
    s=p.read_text()
    assert s.count(a)==1,(file,a)
    p.write_text(s.replace(a,b))
