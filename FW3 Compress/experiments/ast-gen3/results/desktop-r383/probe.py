from pathlib import Path
exec(Path(__file__).with_name('carry.py').read_text())
patch('schedule.hpp','U step=arm==1?2039:arm==2?1021:arm==3?521:arm==4?263:arm==5?1531:4093;', '''U step=arm==1?263:arm==2?1021:arm==3?2039:arm==4?4093:arm==5?1021:2039;''')
patch('schedule.hpp','if(n>=4096)b.offer<16>({1,j-before,i-before,n},U(x.size()));','''if(n>=4096){
                b.offer<16>({1,j-before,i-before,n},U(x.size()));
                if(b.length>=(arm>=5?65536:4096))step=263;
            }''')
(dst/'probe.cpp').write_text(main)
