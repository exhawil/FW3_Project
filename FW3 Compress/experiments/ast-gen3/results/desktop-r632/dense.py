from pathlib import Path
exec(Path(__file__).with_name('stride.py').read_text())
s=(d/'scout.inc').read_text()
patch('scout.inc',s[s.index('            constexpr unsigned scale=arm'):s.index('#ifdef MISS_SYNC',s.index('            constexpr unsigned scale=arm'))],
'''            constexpr unsigned shift=arm==0?7:arm==1?8:arm==2?9:arm==3?10:arm==4?11:arm==5?12:arm==6?13:arm==7?14:17;
            auto delta=step+(gap632>>shift);
''')
