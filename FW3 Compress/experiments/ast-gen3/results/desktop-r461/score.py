from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('schedule.hpp','inline U rankJob(const Job& job){','inline U rankJob(const Job& job,U a=0){')
patch('schedule.hpp','    return rate*left;','''    if(!a)return rate*left;
    if(a==1)return n*(320-dups);
    if(a==2)return n*(512-dups);
    if(a==3)return n*(dups<136?384-dups:2*(256-dups)+8);
    if(a==4)return n*(dups<150?416-dups:264-dups);
    if(a==5)return n*(dups<150?32:8);
    if(a==6)return n*(dups>=144?8:dups>=96?22:dups>=64?30:36);
    if(a==7)return n*(256+dups/2)-(n-left)*96;
    return rate*left;''')
patch('schedule.hpp','if(write)for(auto& j:jobs){','''bool adaptive=write && mode==Prepared && variant;
        if(write)for(auto& j:jobs){''')
patch('schedule.hpp','j.plan.weight=ranked || heavy?rankJob(j):weight(j.raw);','j.plan.weight=adaptive?rankJob(j,variant):ranked || heavy?rankJob(j):weight(j.raw);')
patch('schedule.hpp','if(heavy || ((high>2*low || (write && ranked)) && high>4*frame))','if(adaptive || heavy || ((high>2*low || (write && ranked)) && high>4*frame))')
(dst/'signal.cpp').write_text(main)
