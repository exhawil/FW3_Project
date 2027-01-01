from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
def sub(a,b):patch('schedule.hpp',a,b)
sub('    bool linked=false,joinPrior=false;','''    bool linked=false,joinPrior=false;
public:
    U option=0;
private:
    std::atomic<size_t> posted{0},taken{0};
    std::array<std::atomic<size_t>,maxJoinedJobs> queue;
    bool share=false;
    void verify(size_t i){
        auto& j=jobs[i];
        need(hash(j.restored)==j.borrow.check);
    }
    bool help(){
        auto k=taken.load(std::memory_order_relaxed);
        while(k<posted.load(std::memory_order_relaxed)){
            size_t val=queue[k].load(std::memory_order_acquire);
            if(!val)return false;
            if(taken.compare_exchange_weak(k,k+1,std::memory_order_relaxed)){
                verify(val-1);return true;
            }
        }
        return false;
    }''')
sub('        dispatch();\n    }\nprivate:','''        share=linked && joinPrior && option;
        if(share){
            for(size_t i=0;i<jobs.size();i++)queue[i].store(0,std::memory_order_relaxed);
            posted.store(0,std::memory_order_relaxed);taken.store(0,std::memory_order_relaxed);
        }
        dispatch();
        if(share){
            auto n=taken.load();
            parallelFor(posted.load()-n,[&](size_t k){verify(queue[n+k].load()-1);});
        }
    }
private:''')
sub('            need(hash(j.restored)==j.borrow.check);','''            if(share && nodes[i].first!=SIZE_MAX && depth>=(option-1)%3){
                auto at=posted.fetch_add(1,std::memory_order_relaxed);
                queue[at].store(i+1,std::memory_order_release);
            }else verify(i);''')
sub('            if(k>=order.size())break;','''            if(k>=order.size()){
                if(share)while(help()){}
                break;
            }''')
sub('                if(linked)finish(order[k],0);','''                if(linked)finish(order[k],0);
                if(share && option>=4)help();''')
(dst/'share.cpp').write_text(driver(main))
