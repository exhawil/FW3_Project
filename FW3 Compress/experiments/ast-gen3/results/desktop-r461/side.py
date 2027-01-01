from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('schedule.hpp','    const Prefix* prefix=nullptr;', '    const Prefix* prefix=nullptr;\n    const Links* cached=nullptr;')
patch('schedule.hpp','    bool parallelScout=true;', '    std::function<void(size_t)> idle;\n    bool parallelScout=true;')
patch('schedule.hpp','if(k>=order.size())break;','if(k>=order.size()){if(idle)idle(k-order.size());break;}')
patch('schedule.hpp','auto b=j.prefix->match(j.raw);','auto b=j.cached?*j.cached:j.prefix->match(j.raw);')
patch('window.hpp','    struct Window{','''    struct Entry{Job* j;const Prefix* src;Links found;};
    struct Window{
        std::vector<Entry> next;''')
patch('window.hpp','        std::future<void> future;\n        if(src.left())future=std::async(std::launch::async,&Window::plan,spare,take(),ranked,pool.wordWidth(),nullptr);','''        std::atomic<bool> ready=false;
        std::future<void> future;
        U variant=pool.variant;
        if(src.left() && variant){
            future=std::async(std::launch::async,[&,width=pool.wordWidth(),v=take()]{
                spare->plan(v,ranked,width,nullptr);
                spare->next.clear();
                for(size_t i=0;i<spare->count;++i){
                    auto& prev=i?spare->batches[i-1].prefix:now->batches[now->count-1].prefix;
                    auto& b=spare->batches[i];
                    if(prev.slots && b.prefix.slots)for(auto& j:b.jobs)
                        if(j.raw.size()>=262144)spare->next.push_back({&j,&prev,{}});
                }
                if(variant==6)std::reverse(spare->next.begin(),spare->next.end());
                ready.store(true,std::memory_order_release);
            });
        }else if(src.left())future=std::async(std::launch::async,&Window::plan,spare,take(),ranked,pool.wordWidth(),nullptr);''')
patch('window.hpp','        pool.run(jobs,Prepared,true,nullptr,true,ranked);','''        if(variant && future.valid())pool.idle=[&](size_t i){
            size_t limit=variant==1?4:variant==2?8:variant==3?12:variant==4?16:10;
            if(i>=limit || !ready.load(std::memory_order_acquire))return;
            for(size_t idx=i;idx<spare->next.size() && idx<(variant>=5?2:1)*limit;idx+=limit){
                auto& e=spare->next[idx];
                e.found=e.src->match(e.j->raw);
                e.j->cached=&e.found;
            }
        };
        try{pool.run(jobs,Prepared,true,nullptr,true,ranked);}
        catch(...){pool.idle={};throw;}
        pool.idle={};''')
patch('window.hpp','        retained=std::move(now->batches[now->count-1].prefix);\n        future.get();std::swap(now,spare);','''        future.get();
        retained=std::move(now->batches[now->count-1].prefix);
        std::swap(now,spare);''')
(dst/'side.cpp').write_text(main)
