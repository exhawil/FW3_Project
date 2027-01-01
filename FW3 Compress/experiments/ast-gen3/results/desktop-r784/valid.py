import sys,runpy
from pathlib import Path
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r632/valid.py'))
p=dst/'valid.cpp'
s=p.read_text()
assert s.count('need(changed &&')==1
s=s.replace('need(changed &&','need(!changed &&')
p.write_text(s)
