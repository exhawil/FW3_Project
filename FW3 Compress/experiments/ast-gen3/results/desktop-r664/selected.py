from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
def sub(a,b):patch('schedule.hpp',a,b)
sub('    bool linked=false,joinPrior=false;','''    bool linked=false,joinPrior=false;
    // Only the private joined reader lends checks to other workers. A frame
    // is immutable after its last splice. Descendants may read those bytes
    // before verification, but restore cannot publish them until all checks pass.
    bool lend=false;
    std::array<std::atomic<U>,maxJoinedJobs> checks;
    std::atomic<size_t> posted{0},taken{0};
    void verifyFrame(size_t i){
        auto& j=jobs[i];
        need(hash(j.restored)==j.borrow.check);
    }
    bool helpCheck(){
        auto k=taken.load(std::memory_order_relaxed);
        while(k<posted.load(std::memory_order_relaxed)){
            U slot=checks[k].load(std::memory_order_acquire);
            if(!slot)return false; // a producer is still filling this slot
            if(taken.compare_exchange_weak(k,k+1,std::memory_order_relaxed)){
                verifyFrame(slot-1);
                return true;
            }
        }
        return false;
    }''')
sub('        dispatch();\n    }\nprivate:','''        lend=linked && joinPrior;
        if(lend){
            for(size_t i=0;i<jobs.size();++i)checks[i].store(0,std::memory_order_relaxed);
            posted.store(0,std::memory_order_relaxed);
            taken.store(0,std::memory_order_relaxed);
        }
        dispatch();
        if(lend){
            // No waiting for a missing producer on errors. Dispatch rethrows
            // after all workers exit. Drain any unclaimed suffix on success.
            size_t start=taken.load(std::memory_order_relaxed);
            size_t end=posted.load(std::memory_order_relaxed);
            need(start<=end && end<=jobs.size());
            parallelFor(end-start,[&](size_t k){
                U slot=checks[start+k].load(std::memory_order_relaxed);
                need(slot && slot<=jobs.size());
                verifyFrame(slot-1);
            });
        }
    }
private:''')
sub('            need(hash(j.restored)==j.borrow.check);','''            if(lend && depth && nodes[i].first!=SIZE_MAX){
                // Only the unique last arrival posts, at most once per job.
                auto at=posted.fetch_add(1,std::memory_order_relaxed);
                need(at<jobs.size());
                checks[at].store(U(i+1),std::memory_order_release);
            }else verifyFrame(i);''')
sub('            if(k>=order.size())break;','''            if(k>=order.size()){
                if(lend)while(helpCheck()){}
                break;
            }''')
sub('                if(linked)finish(order[k],0);','''                if(linked)finish(order[k],0);
                if(lend)helpCheck();''')
(dst/'selected.cpp').write_text(main)
