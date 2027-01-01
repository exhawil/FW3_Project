from pathlib import Path
exec(Path(__file__).with_name('common.py').read_text())
patch('schedule.hpp','            if(k>=order.size())break;\n            auto& j=jobs[order[k]];', '''            auto* selected=k<order.size()?&jobs[order[k]]:extra?extra(k-order.size()):nullptr;
            if(!selected)break;
            auto& j=*selected;''')
patch('schedule.hpp','    bool serial()const', '''    std::function<Job*(size_t)> extra;
    U variant()const{return workers.front()->base.api.arm;}
    void publishAll(std::span<Job> work,std::span<Out> spans){
        jobs=work;publish(spans);
    }
    bool serial()const''')
patch('window.hpp','slots*4> storage;', 'slots*8> storage;')
patch('window.hpp','        if(src.left())future=std::async(std::launch::async,&Window::plan,spare,take(),ranked,pool.wordWidth());','''        auto mode=pool.variant();
        bool bridge=mode && src.left() && src.left()<=depth*groupBytes;
        if(src.left() && !bridge)future=std::async(std::launch::async,&Window::plan,spare,take(),ranked,pool.wordWidth());''')
p=dst/'window.hpp'
s=p.read_text()
start=s.index('        for(size_t i=0;i<now->count;++i){')
finish=s.index('        pool.run(jobs,Prepared')
body=s[start:finish]
s=s[:start]+'''        auto flatten=[&](Window* now,Prefix& retained,Counts& stats,std::vector<Job>& jobs,size_t first){
'''+body.replace('storage[jobs.size()]','storage[first+jobs.size()]')+'''        };
        flatten(now,retained,stats,jobs,0);
        std::vector<Job> following;
        Counts added;
        std::vector<size_t> queue;
        std::shared_future<void> prepared;
        if(bridge){
            auto width=pool.wordWidth();
            prepared=std::async(std::launch::async,[&,width,view=take()]{
                spare->plan(view,ranked,width);
                flatten(spare,now->batches[now->count-1].prefix,added,following,jobs.size());
                queue.resize(following.size());
                std::iota(queue.begin(),queue.end(),size_t(0));
                if(mode!=1){
                    for(auto& j:following){
                        j.plan.weight=mode==3?weight(j.raw):rankJob(j);
                        if(mode==4 && j.borrow.length)j.plan.weight=std::max(j.plan.weight,U(22*(j.raw.size()-j.borrow.length)));
                    }
                    std::stable_sort(queue.begin(),queue.end(),[&](auto a,auto b){return following[a].plan.weight>following[b].plan.weight;});
                }
            }).share();
            pool.extra=[&](size_t idx)->Job*{
                prepared.get();
                return idx<queue.size()?&following[queue[idx]]:nullptr;
            };
        }
        try{pool.run(jobs,Prepared,true,nullptr,true,ranked);}
        catch(...){pool.extra={};throw;}
        if(bridge){
            pool.extra={};prepared.get();
            jobs.insert(jobs.end(),following.begin(),following.end());
            stats.jobs+=added.jobs;stats.cuts+=added.cuts;stats.reused+=added.reused;stats.saved+=added.saved;
        }
'''+s[s.index('        size_t index=0;'):]
s=s.replace('        size_t index=0;', '        size_t index=0;\n        auto record=[&](Window* now){')
s=s.replace('        pool.publish(targets);','''        };
        record(now);
        if(bridge)record(spare);
        pool.publishAll(jobs,targets);''')
p.write_text(s)
(dst/'bridge.cpp').write_text(main)
