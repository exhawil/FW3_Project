from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
root=Path(sys.argv[1])
p=root/'scout.inc'
s=p.read_text()
patch=(lab/'quart.py').read_text()
def change(a,b):
    global s
    assert s.count(a)==1,a
    s=s.replace(a,b)
exec(patch[patch.index("change('        }else recent="):patch.rindex('p.write_text(s)')])
change('    constexpr U32 step=experiment==650?3:2;', '''    constexpr U32 step=experiment==650?3:2;
    constexpr unsigned opt=(experiment==650 || experiment==573)?3:0;''')
change('''            if(r0<=pos+2-lower)
                window=((MEM_readLE64(p+2)^MEM_readLE64(p+2-r0))<<8)|1;
            recent=U32(window>>8)==0;''','''            diff=~U64(0);
            if(r0<=pos+2-lower)
                diff=MEM_readLE64(p+2)^MEM_readLE64(p+2-r0);
            recent=U32(diff)==0;
            window=diff<<8;''')
change('            }else stop=extend(q+4,r0);','''            }else if constexpr(opt>=3 && experiment!=420){
                stop=diff?q+(std::countr_zero(diff)>>3):extend(q+8,r0);
            }else stop=extend(q+4,r0);''')
back=(lab.parent/'desktop-r228/clean.py').read_text()
exec(back[back.index("a='            while("):back.index('assert s.count')])
change(a,b)
p.write_text(s)
