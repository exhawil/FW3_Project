from pathlib import Path
exec(Path(__file__).with_name('common.py').read_text())
patch('schedule.hpp','Links match(View x)const{','Links match(View x,U a)const{')
patch('schedule.hpp','match(j.raw)','match(j.raw,w.base.api.arm)')
patch('schedule.hpp','            U i=k+Scout::landmark(p+k);','''            unsigned lead=a==1?4:a==2?8:a==3?16:a==4?32:a==5?64:a==6?8:a==7?16:0;
            if(lead && k+lead*step+96<=x.size()){
                _mm_prefetch((const char*)p+k+lead*step,_MM_HINT_T0);
                if(a>=6)_mm_prefetch((const char*)p+k+lead*step+64,_MM_HINT_T0);
            }
            U i=k+Scout::landmark(p+k);''')
(dst/'pre.cpp').write_text(main)
