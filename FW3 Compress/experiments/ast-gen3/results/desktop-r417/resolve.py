from pathlib import Path
exec(Path(__file__).with_name('seed.py').read_text())
patch('borrow.hpp','    static void prime(','''    void resolve(auto jobs,U* rows){
        slots=std::make_unique<U[]>(1u<<17);
        for(U id=0;id<jobs.size();++id){
            auto x=jobs[id].raw;
            if(!structured(x))continue;
            auto row=rows+id*cap;
            for(U k=0;(k+1)*509+46<=x.size();++k){
                U code=row[k],dx=code&31,tag=(code<<19)&0xff000000u;
                auto& cell=slots[code>>13];
                U old=cell;
                cell=tag|((id+1)<<19)|(k<<5)|dx;
                row[k]=((old^tag)>>24 || !old || ((old>>19)&31)>id)?0:((old&0xffffffu)|(dx<<24));
            }
        }
    }
    static void prime(''')
patch('borrow.hpp','const U* rows=nullptr){','const U* rows=nullptr,U single=0){')
patch('borrow.hpp','for(U id=0;id<jobs.size();++id){\n            if(id)publish(id);','for(U id=cached?single:0;id<(cached?single+1:jobs.size());++id){\n            if(id)publish(id);')
patch('borrow.hpp','            if(!ready){','            if constexpr(!cached)if(!ready){')
p=dst/'borrow.hpp'
s=p.read_text()
a=s.index('                U i=at(k,id),dx=')
b=s.index('                U lane=((old',a)
s=s[:a]+'''                U i=0,old=0;
                if constexpr(cached){
                    static_assert(local && step==509);
                    old=rows[id*cap+k];
                    if(!old)continue;
                    i=at(k,id)+(old>>24);
                    if(i<end)continue;
                    if(waste>=524288 || compared>=2*x.size())break;
                }else{
                    if((k+17)*step<=x.size())_mm_prefetch((const char*)(p+at(k+16,id)),_MM_HINT_T0);
                    i=at(k,id);U dx=0;
                    if constexpr(local){dx=landmark(p+i);i+=dx;}
                    auto h=key(p+i)*0x9e3779b185ebca87ULL;
                    auto& slot=slots[h>>47];old=slot;
                    U tag=U(h)&~mask;
                    slot=tag|(((id+1)*div+k)<<shift)|dx;
                    if(((old^tag)&~mask) || !old || i<end ||
                       (local && (waste>=524288 || compared>=2*x.size())))continue;
                }
'''+s[b:]
p.write_text(s)
patch('window.hpp','struct Row{View x;U lane;U* dest;};','struct Row{View x;U lane;U* dest;size_t part;};')
patch('window.hpp','j*Scout::cap});','j*Scout::cap,tasks.size()-1});')
p=dst/'window.hpp'
s=p.read_text()
a=s.index('                team->parallelFor(count,[&](size_t i){\n                    Scout scout;')
b=s.index('                return;',a)
s=s[:a]+'''                std::vector<Scout> scouts(tasks.size());
                team->parallelFor(tasks.size(),[&](size_t i){
                    auto t=tasks[i];scouts[i].resolve(t.range,t.table);
                });
                team->parallelFor(rows.size(),[&](size_t i){
                    auto r=rows[i];auto t=tasks[r.part];
                    Scout scout;
                    scout.scan<509,true,true,true,true,16,4096,true>(t.range,[](U){},t.table,r.lane);
                });
                for(size_t k=0;k<tasks.size();++k){
                    auto t=tasks[k];bool found=false;size_t examined=0;
                    for(auto& j:t.range)if(Scout::structured(j.raw)){
                        if(!found && examined>=std::max<size_t>(3,(t.range.size()+2)/3))j.borrow={};
                        ++examined;
                        if(j.borrow.length)found=true;
                    }
                    batches[t.i].prefix.keep(slices[t.i],t.range,scouts[k],width.history);
                }
'''+s[b:]
p.write_text(s)
(dst/'resolve.cpp').write_text(main)
