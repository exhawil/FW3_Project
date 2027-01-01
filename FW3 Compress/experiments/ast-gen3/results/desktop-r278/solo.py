from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
p=Path(sys.argv[1])/'scout.inc'
s=p.read_text()
patch=(lab/'micro.py').read_text()
def change(a,b):
    global s
    assert s.count(a)==1,a
    s=s.replace(a,b)
exec(patch[patch.index("change('    auto attempt="):patch.rindex('p.write_text(s)')])
key='    constexpr U32 step=experiment==650?3:2;'
change(key,key+'\n    constexpr unsigned opt=(experiment==650 || experiment==573)?3:0;')
p.write_text(s)
