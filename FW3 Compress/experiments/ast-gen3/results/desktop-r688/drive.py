from pathlib import Path
import runpy,sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
prev=lab.parent/'desktop-r664'
runpy.run_path(str(prev/'final.py'))
main=(dst/'final.cpp').read_text()
def patch(file,a,b):
    p=dst/file
    s=p.read_text()
    assert s.count(a)==1,(file,a)
    p.write_text(s.replace(a,b))
def driver(s):
    return s.replace('        auto c=Clock::now();','        decoder.option=arm;\n        auto c=Clock::now();')
def sub(a,b):patch('schedule.hpp',a,b)
