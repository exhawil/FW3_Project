from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'fast.py').read_text())
patch('schedule.hpp','inline bool scanGroup(','''inline unsigned costArm;
inline U predictJob(View v,U mode){
    if(v.size()<4096)return U(v.size());
    if(mode==1)return U(v.size())*(words::choose(v)?10:17);
    if(mode==2)return rankWeight(v);
    if(mode==5)return U(v.size())*(words::choose(v)?10:7);
    U seen[512]={};
    U count=0,words=0;
    for(size_t j=0;j<16;++j){
        auto p=v.data()+(((v.size()-128)*j/15)&~size_t(3));
        for(size_t i=0;i<128;i+=8){
            auto a=key(p+i);
            U h=U(a*11400714819323198485ull>>32);
            auto& bin=seen[h>>23];count+=bin!=h;bin=h;
            words+=!(a&0xff00ff00ff00ff00ull) || !(a&0xff00ff00ff00ffull);
        }
    }
    return U(v.size())*(120+count+((mode==4 || mode==6)?(256-words):0));
}
inline bool scanGroup('''.replace('if(mode==2)return rankWeight(v);','if(mode==2)return weight(v);'))
patch('schedule.hpp','        if(write)for(auto& j:jobs){','''        bool heavy=costArm && workers.size()>1 && !jobs.empty() &&
            (write?(words::choose(jobs.front().raw)!=0):std::any_of(jobs.begin(),jobs.end(),[](auto& j){return j.wire().size()>=header && j.wire()[11]==Shrink;}));
        if(write)for(auto& j:jobs){''')
patch('schedule.hpp','j.plan.weight=ranked?rankJob(j):weight(j.raw);','j.plan.weight=heavy?(costArm==2?rankJob(j):predictJob(j.raw,costArm)):(ranked?rankJob(j):weight(j.raw));')
patch('schedule.hpp','                auto tag=B(j.wire()[11]);','''                if(heavy)return j.restored.size()+j.length*8;
                auto tag=B(j.wire()[11]);''')
patch('schedule.hpp','if((high>2*low || (write && ranked)) && high>4*frame)','if(heavy || ((high>2*low || (write && ranked)) && high>4*frame))')
patch('schedule.hpp','if(!scans.empty() && workers.size()>1)','if(!scans.empty() && workers.size()>1 && !heavy)')
s=(dst/'fast.cpp').read_text()
s=s[:s.index('        need(arm<=6)')]+'''        need(arm<=6);api.predict=true;api.word=3;rankTrial=2;lanesAvailable=width;costArm=arm;
'''+s[s.index('        resident::Borrowed src'):]
s=s.replace('        std::fill(result.begin()', '''        if(expected.empty())expected.assign(wire.begin(),wire.end());
        else need(wire.size()==expected.size() && std::memcmp(wire.data(),expected.data(),wire.size())==0);
        std::fill(result.begin()''')
(dst/'order.cpp').write_text(s)
