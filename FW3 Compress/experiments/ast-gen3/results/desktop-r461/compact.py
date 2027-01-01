from pathlib import Path
exec(Path(__file__).with_name('fresh.py').read_text())
patch('schedule.hpp','    U variant=0;', '    bool compactRank=true;')
main=main.replace('need(arm<=9);team.variant=arm;', 'need(arm<=1);team.compactRank=arm!=0;')
patch('schedule.hpp','inline U rankJob(const Job& job){','template<bool compact=false>\ninline U rankJob(const Job& job){')
patch('schedule.hpp','    U rate=(mass<28', '''    // Three dense groups have few jobs left to absorb a cost underestimate.
    // Charge every byte for some work even on apparently sparse input.
    if constexpr(compact)return n*(320-dups);
    U rate=(mass<28''')
patch('schedule.hpp','bool reserved=false,bool ranked=false){','bool reserved=false,bool ranked=false,bool compact=false){')
patch('schedule.hpp','''        if(write)for(auto& j:jobs){
            j.plan={};
            if(mode>=Ordered && workers.size()>1)j.plan.weight=ranked || heavy?rankJob(j):weight(j.raw);
        }''','''        bool smooth=write && compact && compactRank && !heavy;
        if(smooth){
            size_t repeated=0;
            for(auto& j:jobs){
                j.plan={};
                j.plan.weight=rankJob<true>(j);
                repeated+=j.plan.weight<160*j.raw.size();
            }
            // In highly repetitive queues add back the old signal to
            // distinguish isolated expensive jobs from cheap neighbours.
            if(repeated*2>jobs.size())for(auto& j:jobs)j.plan.weight+=8*weight(j.raw);
        }else if(write)for(auto& j:jobs){
            j.plan={};
            if(mode>=Ordered && workers.size()>1)j.plan.weight=ranked || heavy?rankJob(j):weight(j.raw);
        }''')
patch('schedule.hpp','if(heavy || ((high>2*low || (write && ranked)) && high>4*frame))','if(smooth || heavy || ((high>2*low || (write && ranked)) && high>4*frame))')
patch('window.hpp','pool.run(jobs,Prepared,true,nullptr,true,ranked);','pool.run(jobs,Prepared,true,nullptr,true,ranked,depth==3);')
assert 'team.compactRank' in main
(dst/'compact.cpp').write_text(main)
