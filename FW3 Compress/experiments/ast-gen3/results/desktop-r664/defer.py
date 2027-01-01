from pathlib import Path
exec(Path(__file__).with_name('drive.py').read_text())
def sub(a,b):patch('schedule.hpp',a,b)
sub('    bool linked=false,joinPrior=false;','''    bool linked=false,joinPrior=false;
public:
    U option=0;
private:
    std::vector<size_t> checks;
    void verify(size_t i){
        auto& j=jobs[i];
        need(hash(j.restored)==j.borrow.check);
    }
    bool offload(size_t i){return option && joinPrior && (option%2 || nodes[i].first!=SIZE_MAX);}''')
sub('        dispatch();\n    }\nprivate:','''        checks.clear();
        if(linked && joinPrior && option)for(size_t i=0;i<jobs.size();++i){
            auto tag=jobs[i].wire()[11];
            if((linkedKind(tag)||pastKind(tag)) && offload(i))checks.push_back(i);
        }
        dispatch();
        if(!checks.empty()){
            if(option>=3)std::erase_if(checks,[&](size_t i){return nodes[i].pending.load(std::memory_order_relaxed)==2;});
            parallelFor(checks.size(),[&](size_t k){
                auto i=checks[k];
                need(nodes[i].pending.load(std::memory_order_relaxed)==0);
                verify(i);
            });
        }
    }
private:''')
sub('            need(hash(j.restored)==j.borrow.check);','''            if(!offload(i))verify(i);
            else if(option>=3)nodes[i].pending.store(0,std::memory_order_release);''')
# distinguish pending 0 before copies vs ready
sub('else if(option>=3)nodes[i].pending.store(0,','else if(option>=3)nodes[i].pending.store(~U(0),')
sub('==2;});','==~U(1);});')
sub('std::memory_order_relaxed)==0);','std::memory_order_relaxed)==(option>=3?~U(0):0));')
sub('            if(k>=order.size())break;','''            if(k>=order.size()){
                if(option<3 || k-order.size()>=checks.size())break;
                auto i=checks[k-order.size()];
                if(nodes[i].pending.load(std::memory_order_acquire)==~U(0)){
                    verify(i);
                    nodes[i].pending.store(~U(1),std::memory_order_relaxed);
                }
                continue;
            }''')
(dst/'defer.cpp').write_text(driver(main))
