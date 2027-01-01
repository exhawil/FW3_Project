from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('schedule.hpp','inline U rankJob(const Job& job){','inline U rankJob(const Job& job,U a=0){')
patch('schedule.hpp','    return rate*left;', '''    if(a && rate==1 && job.borrow.length){
        if(a==1)return 16*left;
        if(a==2)return 23*left;
        if(a==3)return 25*n;
    }
    if(a==4 && rate==1 && dups<96)return 16*left;
    if(a==5 && rate==1)return 23*left;
    if(a==6 && job.borrow.length)return std::max(rate*left,18*n);
    if(a==7 && rate==1)return 19*n;
    return rate*left;''')
patch('schedule.hpp','ranked || heavy?rankJob(j):weight(j.raw);','ranked || heavy?rankJob(j,ranked?variant:0):weight(j.raw);')
(dst/'risk.cpp').write_text(main)
