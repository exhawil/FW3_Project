from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r298/verify.py'))
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
patch('route-run.hpp','bool word=false;','bool word=false;\n    U trial=0;')
patch('engine.hpp','namespace slab {',(lab/'patchwork.inc').read_text()+'\nnamespace slab {')
patch('engine.hpp','                auto count=(n/(64u<<mode)+7)/8;', '''                if(base.api.trial){
                    constexpr U limits[]={0,0,1,4,16,64};
                    B table[frame/512];
                    size_t count=n/512;
                    size_t len=fringe::fold(x,scratch,table,phase==2,limits[base.api.trial]);
                    if(len+count<n*7/8){
                        std::memcpy(scratch+len,table,count);len+=count;
                        auto z=base.pack({scratch,len},out);
                        if(z && z+13<n){
                            auto meta=out.data()+z;
                            put(meta,hash(x));put(meta+8,U(len));meta[12]=B(5+8*(phase==2));
                            return finish(Shrink,z+13);
                        }
                    }
                }else{
                auto count=(n/(64u<<mode)+7)/8;''')
patch('engine.hpp','            }\n        }\n        if(base.api.predict && rgb::eligible(x)){','''                }
            }
        }
        if(base.api.predict && rgb::eligible(x)){''')
patch('engine.hpp','            need(meta[12]<16 && mode==3','''            if(mode==5){
                need(meta[12]<16 && len>=n/2 && len<n*7/8);
                base.unpack(s,y.first(len));
                fringe::unfold(y,len,(meta[12]&8)!=0);
                need(hash(y)==key(meta.data()));return;
            }
            need(meta[12]<16 && mode==3''')
s=(dst/'verify.cpp').read_text().replace('need(arm<=1);api.predict=true;api.word=arm!=0;', 'need(arm<=5);api.predict=api.word=true;api.trial=arm;')
(dst/'patchwork.cpp').write_text(s)
