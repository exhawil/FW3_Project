from pathlib import Path
exec(Path(__file__).with_name('common.py').read_text())
patch('schedule.hpp','if(write)return size_t(j.plan.weight);','''if(write){
                      auto rank=size_t(j.plan.weight);
                      auto a=workers.front()->base.api.arm;
                      if(!ranked || !a)return rank;
                      auto n=j.raw.size(),m=j.borrow.length;
                      if(a==1)return rank+size_t(m)*16;
                      if(a==2)return rank+size_t(m)*32;
                      if(a==3)return m?std::max(rank,22*(n-m)):rank;
                      if(a==4)return m?std::max(rank,20*n-12*m):rank;
                      if(a==5)return m?std::max(rank,26*n-20*m):rank;
                      if(a==6)return m?std::max(rank,32*n-28*m):rank;
                      if(a==7)return m?std::max(rank,24*(n-m))+2*n*(j.prefix!=nullptr):rank;
                      return rank;
                  }'''.replace('auto n=j.raw.size(),m=', 'size_t n=j.raw.size(),m='))
(dst/'weight.cpp').write_text(main)
