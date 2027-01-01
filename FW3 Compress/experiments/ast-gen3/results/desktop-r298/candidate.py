from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'fast.py').read_text())
f=dst/'engine.hpp'
s=f.read_text().replace('U mode=base.api.word;','constexpr U mode=3;')
s=s.replace('B flags[frame/128/8];','B flags[frame/512/8];')
s=s.replace('auto compact=mode==1?slab::fold<128>:mode==2?slab::fold<256>:mode==3?slab::fold<512>:slab::fold<1024>;','auto compact=slab::fold<512>;')
s=s.replace('mode>=1 && mode<=4','mode==3')
s=s.replace('auto expand=mode==1?slab::unfold<128>:mode==2?slab::unfold<256>:mode==3?slab::unfold<512>:slab::unfold<1024>;','''size_t folded=0;
            for(auto bits:flags)folded+=std::popcount(U(bits));
            need(len+folded*256==n);
            auto expand=slab::unfold<512>;''')
f.write_text(s)
patch('route-run.hpp','unsigned word=0;','bool word=false;')
patch('schedule.hpp','    bool serial()const{return workers.size()==1;}','''    bool serial()const{return workers.size()==1;}
    U wordWidth()const{return workers.front()->base.api.word?U(workers.size()):0;}''')
patch('schedule.hpp','        if(write)for(auto& j:jobs){','''        bool heavy=workers.size()>1 && !jobs.empty() &&
            (write?(wordWidth() && words::choose(jobs.front().raw)):
             std::any_of(jobs.begin(),jobs.end(),[](auto& j){return j.wire().size()>=header && j.wire()[11]==Shrink;}));
        if(write)for(auto& j:jobs){''')
patch('schedule.hpp','j.plan.weight=ranked?rankJob(j):weight(j.raw);','j.plan.weight=ranked || heavy?rankJob(j):weight(j.raw);')
patch('schedule.hpp','                auto tag=B(j.wire()[11]);','''                if(heavy)return j.restored.size()+j.length*8;
                auto tag=B(j.wire()[11]);''')
patch('schedule.hpp','if((high>2*low || (write && ranked)) && high>4*frame)','if(heavy || ((high>2*low || (write && ranked)) && high>4*frame))')
patch('schedule.hpp','if(!scans.empty() && workers.size()>1)','if(!scans.empty() && workers.size()>1 && !heavy)')
f=dst/'stream.hpp'
s=f.read_text()
s=s[:s.index('inline U rankTrial')]+'''inline size_t quota(View x,U width){
    if(width<2 || x.size()<frame || !words::choose(x))return frame;
    constexpr size_t unit=128u<<10;
    size_t target=std::min<size_t>({2*width,x.size()/(1u<<20),slots});
    return std::min(frame,((x.size()-1)/target/unit+1)*unit);
}
'''+s[s.index('struct Batch {'):]
s=s.replace('void plan(std::span<T> data,Counts& stats){','void plan(std::span<T> data,Counts& stats,U width=0){')
s=s.replace('quota(data,lanesAvailable,rankTrial)','quota(data,width)')
s=s.replace('g->batch.template plan<regions>(data,g->local);','g->batch.template plan<regions>(data,g->local,pool.wordWidth());')
s=s.replace('count+3+(data.size()-parent+frame-1)/frame','count+3+(data.size()-parent+maximum-1)/maximum')
f.write_text(s)
patch('window.hpp','        void plan(View input,bool parallel){','        void plan(View input,bool parallel,U width){')
patch('window.hpp','.plan(v,part[count]);','.plan(v,part[count],width);')
patch('window.hpp','.plan(slices[i],part[i]);','.plan(slices[i],part[i],width);')
patch('window.hpp','now->plan(take(),ranked);','now->plan(take(),ranked,pool.wordWidth());')
patch('window.hpp','&Window::plan,spare,take(),ranked);','&Window::plan,spare,take(),ranked,pool.wordWidth());')
s=(dst/'slab.cpp').read_text().replace('need(arm<=4);api.predict=true;api.word=arm;', 'need(arm<=1);api.predict=true;api.word=arm!=0;')
(dst/'candidate.cpp').write_text(s)
