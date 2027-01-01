from pathlib import Path
exec(Path(__file__).with_name('carry.py').read_text())
patch('schedule.hpp','    Links match(View x)const{',(lab/'merge.inc').read_text()+'\n    Links match(View x)const{')
patch('schedule.hpp','if(b.length>j.borrow.length)j.borrow=b,past=true;', 'past=j.prefix->combine(j.borrow,b,U(j.raw.size()));')
patch('schedule.hpp','U step=arm==1?2039:arm==2?1021:arm==3?521:arm==4?263:arm==5?1531:4093;', 'U step=arm==1?521:263;')
patch('borrow.hpp','need(b.back && b.back<cohort', 'need((b.back || count>1) && b.back<cohort')
patch('schedule.hpp','                nodes[i].pending.store(b.count+1,std::memory_order_relaxed);','''                U pending=1;
                for(U k=0;k<b.count;++k)pending+=b.spans[k].back!=0;
                need(pending>1);
                nodes[i].pending.store(pending,std::memory_order_relaxed);''')
patch('schedule.hpp','                    need(span.back<=i%cohort);','''                    if(!span.back){
                        auto prior=jobs[i].prior;
                        need(span.src<prior.size() && span.length<=prior.size()-span.src);
                        continue;
                    }
                    need(span.back<=i%cohort);''')
patch('schedule.hpp','auto fragment=jobs[i-b.back].restored.subspan(b.src,b.length);','auto fragment=(b.back?View(jobs[i-b.back].restored):j.prior).subspan(b.src,b.length);')
(dst/'blend.cpp').write_text(main)
