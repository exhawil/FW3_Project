from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('schedule.hpp','        if(write)for(auto& j:jobs){','''        bool change=mode==Prepared && write && variant;
        if(write)for(auto& j:jobs){''')
patch('schedule.hpp','j.plan.weight=ranked || heavy?rankJob(j):weight(j.raw);','''{
                U r=ranked || heavy || (change && variant>=3)?rankJob(j):weight(j.raw);
                U n=U(j.raw.size());
                if(change){
                    if(variant==1)r=0;
                    if(variant==2)r=n;
                    if(variant==4)r+=n*24;
                    if(variant==5)r=std::max(r,n*14);
                    if(variant==6)r=std::max(r,n*12)+n*8;
                    if(variant==7)r=r>n*4?n*48-r/2:r+n*24;
                }
                j.plan.weight=r;
            }''')
patch('schedule.hpp','if(heavy || ((high>2*low || (write && ranked)) && high>4*frame))','if(change || heavy || ((high>2*low || (write && ranked)) && high>4*frame))')
(dst/'tri.cpp').write_text(main)
