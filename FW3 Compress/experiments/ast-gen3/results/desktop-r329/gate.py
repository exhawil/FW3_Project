from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'candidate.py').read_text())
patch('route-run.hpp','bool fringe=false;', 'unsigned fringe=0;')
patch('engine.hpp','namespace fringe {','''namespace fringe {
struct Budget{
    U width=0,mode=0;
    explicit operator bool()const{return width>0;}
};
inline bool repeated(View x,U goal){
    // 128 aligned 4-word keys. Table collisions may suppress a hit,
    // but only identical nonzero keys count as a repeat.
    uint64_t slots[256]{};
    for(size_t i=0;i<16;i++){
        auto p=x.data()+(((x.size()-64)*i/15)&~size_t(1));
        for(size_t k=0;k<64;k+=8){
            auto v=key(p+k);
            auto& cell=slots[(v*11400714819323198485ull)>>56];
            if(v && v==cell && !--goal)return true;
            cell=v;
        }
    }
    return false;
}''')
patch('engine.hpp','if(base.api.fringe){', 'if(base.api.fringe && (base.api.fringe<=2 || fringe::repeated(x,base.api.fringe==3?1:4))){')
patch('schedule.hpp','U wordWidth()const{','fringe::Budget wordWidth()const{')
patch('schedule.hpp','if(!api.word)return 0;', 'if(!api.word)return {};')
patch('schedule.hpp','return api.fringe && width>=2 ? (width*9+2)/5 : width*2;','return {width,api.fringe};')
patch('window.hpp','void plan(View input,bool parallel,U width)', 'void plan(View input,bool parallel,fringe::Budget width)')
patch('stream.hpp','inline size_t quota(View x,U width){','inline size_t quota(View x,fringe::Budget budget){')
patch('stream.hpp','if(width<=2 || x.size()<frame || !words::choose(x))return frame;', '''if(budget.width<2 || x.size()<frame || !words::choose(x))return frame;
    size_t width=budget.width*2;
    if(budget.mode && (budget.mode==1 || fringe::repeated(x,budget.mode==4?4:1)))
        width=(budget.width*9+2)/5;''')
patch('stream.hpp','Counts& stats,U width=0','Counts& stats,fringe::Budget width={}')
(dst/'gate.cpp').write_text((dst/'candidate.cpp').read_text().replace('need(arm<=1);api.predict=api.word=true;api.fringe=arm!=0;', 'need(arm<=4);api.predict=api.word=true;api.fringe=arm;'))
