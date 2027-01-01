from pathlib import Path
exec(Path(__file__).with_name('smooth.py').read_text())
patch('schedule.hpp','        if(mode>=Ordered && workers.size()>1){\n            auto cost=', '''        if(taper){
            size_t weak=0;
            for(auto& j:jobs){
                j.plan.weight=rankJob(j,1);
                weak+=j.plan.weight<160*j.raw.size();
            }
            if(weak*2>jobs.size())for(auto& j:jobs){
                U w=weight(j.raw);
                if(variant==1)j.plan.weight=w;
                if(variant==2)j.plan.weight+=w*4;
                if(variant==3)j.plan.weight+=w*8;
                if(variant==4)j.plan.weight+=w*16;
                if(variant==5)j.plan.weight+=w*24;
            }
        }
        if(mode>=Ordered && workers.size()>1){
            auto cost=''')
patch('schedule.hpp','j.plan.weight=ranked || heavy || taper?rankJob(j,taper):weight(j.raw);','j.plan.weight=taper?0:ranked || heavy?rankJob(j):weight(j.raw);')
(dst/'hybrid.cpp').write_text(main)
