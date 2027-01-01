from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r298/verify.py'))
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
patch('route-run.hpp','bool word=false;', 'bool word=false;\n    bool fringe=false;')
patch('engine.hpp','namespace slab {',(lab/'fringe.hpp').read_text()+'\nnamespace slab {')
patch('engine.hpp','                auto count=(n/(64u<<mode)+7)/8;', '''                if(base.api.fringe){
                    size_t offset=0;
                    auto digest=hash(x);
                    auto dst=scratch+9*(n/512);
                    size_t len=phase==2?fringe::fold<true>(x,dst,scratch,offset):fringe::fold<false>(x,dst,scratch,offset);
                    if(len){
                        size_t z=base.pack({scratch+offset,len},out);
                        if(z && z+13<n){
                            auto meta=out.data()+z;
                            put(meta,digest);put(meta+8,U(len));meta[12]=B(6+8*(phase==2));
                            return finish(Shrink,z+13);
                        }
                    }
                }else{
                auto count=(n/(64u<<mode)+7)/8;''')
patch('engine.hpp','            }\n        }\n        if(base.api.predict && rgb::eligible(x)){','''                }
            }
        }
        if(base.api.predict && rgb::eligible(x)){''')
patch('engine.hpp','            need(meta[12]<16 && mode==3','''            if(mode==6){
                need(meta[12]<16 && len>=n/2 && len<n*7/8);
                base.unpack(s,y.last(len));
                if(meta[12]&8)fringe::unfold<true>(y,len,key(meta.data()));
                else fringe::unfold<false>(y,len,key(meta.data()));
                return;
            }
            need(meta[12]<16 && mode==3''')
patch('schedule.hpp','    U wordWidth()const{return workers.front()->base.api.word?U(workers.size()):0;}', '''    U wordWidth()const{
        auto& api=workers.front()->base.api;
        if(!api.word)return 0;
        auto width=U(workers.size());
        return api.fringe && width>=2 ? (width*9+2)/5 : width*2;
    }''')
patch('stream.hpp','if(width<2 || x.size()<frame','if(width<=2 || x.size()<frame')
patch('stream.hpp','{2*width,x.size()/(1u<<20),slots}', '{width,x.size()/(1u<<20),slots}')
s=(dst/'verify.cpp').read_text().replace('need(arm<=1);api.predict=true;api.word=arm!=0;', 'need(arm<=1);api.predict=api.word=true;api.fringe=arm!=0;')
(dst/'candidate.cpp').write_text(s)
