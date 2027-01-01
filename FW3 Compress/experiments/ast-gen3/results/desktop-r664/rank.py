from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
def sub(a,b):patch('schedule.hpp',a,b)
sub('    bool linked=false,joinPrior=false;','''    bool linked=false,joinPrior=false;
public:
    U option=0;
private:
    void rank(){
        std::array<size_t,maxJoinedJobs> depth{},tail{},cost{};
        for(size_t i=0;i<jobs.size();++i){
            for(auto k=nodes[i].first;k!=SIZE_MAX;k=edges[k].next){
                auto c=edges[k].child;
                depth[c]=std::max(depth[c],depth[i]+1);
            }
        }
        for(size_t i=jobs.size();i-->0;){
            for(auto k=nodes[i].first;k!=SIZE_MAX;k=edges[k].next)
                tail[i]=std::max(tail[i],tail[edges[k].child]+1);
            auto& j=jobs[i];
            size_t bytes=j.restored.size()+j.length*4;
            if(option==1)cost[i]=tail[i];
            if(option==2)cost[i]=bytes+tail[i]*frame;
            if(option==3)cost[i]=bytes;
            if(option==4)cost[i]=maxJoinedJobs-depth[i];
            if(option==5)cost[i]=bytes+(maxJoinedJobs-depth[i])*frame/2;
            if(option==6)cost[i]=tail[i]*2+maxJoinedJobs-depth[i];
        }
        std::stable_sort(order.begin(),order.end(),[&](auto a,auto b){return cost[a]>cost[b];});
    }''')
sub('        dispatch();\n    }\nprivate:','''        if(linked && joinPrior && option)rank();
        dispatch();
    }
private:''')
(dst/'rank.cpp').write_text(driver(main))
