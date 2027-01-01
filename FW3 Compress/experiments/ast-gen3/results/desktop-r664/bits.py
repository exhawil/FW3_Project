from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
def sub(a,b):patch('schedule.hpp',a,b)
sub('    bool linked=false,joinPrior=false;','''    bool linked=false,joinPrior=false;
public:
    U option=0;
private:
    std::array<std::atomic<uint64_t>,(maxJoinedJobs+63)/64> readyChecks{};
    size_t lanes=0;
    void help(bool drain){
        for(size_t k=0;k<lanes;k++){
            auto& q=readyChecks[k];
            auto v=q.load(std::memory_order_relaxed);
            while(v){
                auto next=v&(v-1);
                if(q.compare_exchange_weak(v,next,std::memory_order_acquire,std::memory_order_relaxed)){
                    auto& j=jobs[k*64+std::countr_zero(v)];
                    need(j.borrow.check==hash(j.restored));
                    if(!drain)return;
                    v=q.load(std::memory_order_relaxed);
                }
            }
        }
    }''')
sub('        dispatch();\n    }\nprivate:','''        lanes=linked && joinPrior && option?(jobs.size()+63)/64:0;
        for(size_t k=0;k<lanes;++k)readyChecks[k].store(0,std::memory_order_relaxed);
        dispatch();
        for(size_t k=0;k<lanes;++k)need(!readyChecks[k].load(std::memory_order_relaxed));
    }
private:''')
sub('            need(hash(j.restored)==j.borrow.check);','''            if(lanes && depth>0 && ((option-1)%3==0 || ((option-1)%3==1?nodes[i].first!=SIZE_MAX:depth>=3)))
                readyChecks[i/64].fetch_or(uint64_t(1)<<(i%64),std::memory_order_release);
            else need(hash(j.restored)==j.borrow.check);''')
sub('            if(k>=order.size())break;','''            if(k>=order.size()){
                if(lanes)help(true);
                break;
            }''')
sub('                if(linked)finish(order[k],0);','''                if(linked)finish(order[k],0);
                if(lanes)help(option>=4);''')
(dst/'bits.cpp').write_text(driver(main))
