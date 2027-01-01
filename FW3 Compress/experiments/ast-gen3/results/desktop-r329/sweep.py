from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r298/verify.py'))
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
patch('stream.hpp','inline size_t quota(View x,U width){','''inline unsigned trial;
inline size_t quota(View x,U width){
    if(trial>=4 && words::choose(x)){
        if(trial==9)return frame;
        constexpr size_t grain=128u<<10;
        size_t goal=std::min<size_t>(x.size()/(1u<<20),size_t(width)*(12-trial)/5);
        if(goal>=2)return std::min(frame,((x.size()-1)/goal/grain+1)*grain);
    }''')
patch('stream.hpp','if(fresh)parent=std::min(data.size(),maximum);','''if(fresh){
                parent=std::min(data.size(),maximum);
                if(!count && trial && trial<=3 && maximum<frame){
                    auto room=maximum-(data.size()-1)%maximum-1;
                    auto shift=(room*trial/3)&~size_t(511);
                    parent-=shift;
                }
            }''')
s=(dst/'verify.cpp').read_text()
s=s.replace('need(arm<=1);api.predict=true;api.word=arm!=0;', 'need(arm<=9);api.predict=api.word=true;trial=arm;')
(dst/'sweep.cpp').write_text(s)
