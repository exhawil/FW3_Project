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
change(key,key+'\n    constexpr unsigned opt=(experiment==650 || experiment==573)?2:0;')
change('''                        if constexpr(opt==3 || opt==5){
                            if(end-next>=8){put(cursor+2);put(next-2);}
                        }''','''                        if(end-next>=8)put(next-2);''')
p.write_text(s)
