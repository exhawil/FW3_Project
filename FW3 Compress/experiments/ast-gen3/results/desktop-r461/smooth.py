from pathlib import Path
exec(Path(__file__).with_name('fresh.py').read_text())
patch('schedule.hpp','inline U rankJob(const Job& job){','inline U rankJob(const Job& job,U taper=0){')
patch('schedule.hpp','    return rate*left;', '''    if(taper==1)return n*(320-dups);
    if(taper==2)return n*(dups<136?384-dups:2*(256-dups)+8);
    if(taper==3)return n*(320-dups)-std::min(n,job.borrow.length)*48;
    if(taper==4)return n*(256-dups/2);
    if(taper==5)return n*(288-dups);
    if(taper==6)return n*(dups<150?32:8);
    return rate*left;''')
patch('schedule.hpp','bool reserved=false,bool ranked=false){','bool reserved=false,bool ranked=false,bool compact=false){')
patch('schedule.hpp','        if(write)for(auto& j:jobs){','''        U taper=write && compact && !heavy?variant:0;
        if(write)for(auto& j:jobs){''')
patch('schedule.hpp','ranked || heavy?rankJob(j):weight(j.raw);','ranked || heavy || taper?rankJob(j,taper):weight(j.raw);')
patch('schedule.hpp','if(heavy || ((high>2*low || (write && ranked)) && high>4*frame))','if(taper || heavy || ((high>2*low || (write && ranked)) && high>4*frame))')
patch('window.hpp','pool.run(jobs,Prepared,true,nullptr,true,ranked);','pool.run(jobs,Prepared,true,nullptr,true,ranked,depth==3);')
(dst/'smooth.cpp').write_text(main)
