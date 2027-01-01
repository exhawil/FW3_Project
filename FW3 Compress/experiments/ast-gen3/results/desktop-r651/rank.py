from pathlib import Path
exec(Path(__file__).with_name('graph.py').read_text())
patch('schedule.hpp','    bool linked=false,joinPrior=false;','''public:
    U option=0;
private:
    bool linked=false,joinPrior=false;''')
patch('resident.hpp','if(queued && hadAlias)','if(queued && (hadAlias || pool.option==9))')
patch('schedule.hpp','                if(heavy)return j.restored.size()+j.length*8;', '''                if(!localIndex.empty() && option>0 && option<7){
                    auto n=j.restored.size(),z=std::min(j.length,n);
                    auto tag=j.wire()[11];
                    auto cost=n+5*z;
                    if(option==1)return cost;
                    if(option==2)return n+z;
                    if(tag==Direct || tag==Raw)return n;
                    if(pastKind(tag) || linkedKind(tag))return option==3?cost:n*2+z*2;
                    if(tag==Duo){
                        auto view=j.wire();
                        if(view.size()>header+9 && view[header]==151 && view[header+9]==244)return n*3/2;
                        if(option==5 || option==6)cost=n*2+std::min(4*z,2*n);
                        if(option==6 && view.size()>header && view[header]!=151)cost+=n;
                    }
                    return cost;
                }
                if(heavy)return j.restored.size()+j.length*8;''')
patch('schedule.hpp','if(smooth || heavy || ((high>2*low','if((!localIndex.empty() && option>0 && option<7) || smooth || heavy || ((high>2*low')
main=main.replace('resident::Pending pending{pool,arm};','pool.option=arm;resident::Pending pending{pool,8};')
(dst/'rank.cpp').write_text(main)
