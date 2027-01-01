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
inline size_t quota(View x,U width){''')
patch('stream.hpp','        size_t parent=0,forced=0;', '''        size_t parent=0,forced=0;
        size_t balance=0,remaining=0;
        if(trial && maximum<frame && data.size()>=size_t(width)*(1u<<20)){
            auto p=(trial-1)%3;
            remaining=width+(width*(2-p))/5;
            balance=(trial<4?width/2:trial<7?width*2/3:width*4/5);
            if(remaining>slots || remaining<=balance || data.size()>remaining*frame)remaining=balance=0;
        }''')
patch('stream.hpp','if(fresh)parent=std::min(data.size(),maximum);','''if(fresh){
                if(remaining){
                    constexpr size_t unit=128u<<10;
                    size_t goal=remaining+balance;
                    size_t len=((data.size()-1)/goal/unit+1)*unit;
                    size_t want=balance?2*len:len;
                    auto lo=data.size()>(remaining-1)*frame?data.size()-(remaining-1)*frame:1;
                    parent=std::clamp(want,lo,std::min(frame,data.size()));
                    if(balance)--balance;
                    --remaining;
                    maximum=frame;
                }else parent=std::min(data.size(),maximum);
            }''')
patch('stream.hpp','}else if(count+1+(data.size()-parent+maximum-1)/maximum<slots){','}else if(!remaining && count+1+(data.size()-parent+maximum-1)/maximum<slots){')
s=(dst/'verify.cpp').read_text().replace('need(arm<=1);api.predict=true;api.word=arm!=0;', 'need(arm<=9);api.predict=api.word=true;trial=arm;')
(dst/'tier.cpp').write_text(s)
