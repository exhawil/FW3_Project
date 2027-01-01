from pathlib import Path
exec(Path(__file__).with_name('carry.py').read_text())
patch('schedule.hpp','U step=arm==1?2039:arm==2?1021:arm==3?521:arm==4?263:arm==5?1531:4093;', 'constexpr U step=263;')
patch('schedule.hpp','if(write)return size_t(j.plan.weight);','''if(write){
                      size_t cost=j.plan.weight;
                      if(!j.prefix)return cost;
                      switch(j.prefix->arm){
                      case 2:return cost*5/4;
                      case 3:return cost*2;
                      case 4:return cost*3/4;
                      case 5:return cost/2;
                      case 6:return cost+j.borrow.length*8;
                      default:return cost;
                      }
                  }''')
(dst/'order.cpp').write_text(main)
