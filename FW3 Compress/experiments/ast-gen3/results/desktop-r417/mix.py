from pathlib import Path
exec(Path(__file__).with_name('resolve.py').read_text())
patch('window.hpp','auto mode=team->variant();','auto mode=3u;')
patch('schedule.hpp','Links match(View x)const{','Links match(View x,U a)const{')
patch('schedule.hpp','match(j.raw)','match(j.raw,w.base.api.arm)')
patch('schedule.hpp','            U i=k+Scout::landmark(p+k);','''            unsigned lead=a==2?8:a==3?16:a==4?32:0;
            if(lead && k+lead*step+96<=x.size()){
                _mm_prefetch((const char*)p+k+lead*step,_MM_HINT_T0);
                _mm_prefetch((const char*)p+k+lead*step+64,_MM_HINT_T0);
            }
            U i=k+Scout::landmark(p+k);''')
(dst/'mix.cpp').write_text(main)
