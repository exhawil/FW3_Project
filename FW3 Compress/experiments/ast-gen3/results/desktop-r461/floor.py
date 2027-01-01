from pathlib import Path
exec(Path(__file__).with_name('driver.py').read_text())
patch('schedule.hpp','if(write)return size_t(j.plan.weight);','''if(write){
                      size_t r=j.plan.weight,n=j.raw.size();
                      if(mode!=Prepared || !variant)return r;
                      switch(variant){
                      case 1:return std::max(r,8*n);
                      case 2:return std::max(r,13*n);
                      case 3:return std::max(r,16*n);
                      case 4:return r+8*n;
                      case 5:return r+24*n;
                      case 6:return n;
                      case 7:return n*8+r+(j.prefix?4*n:0);
                      default:return r;
                      }
                  }''')
(dst/'floor.cpp').write_text(main)
