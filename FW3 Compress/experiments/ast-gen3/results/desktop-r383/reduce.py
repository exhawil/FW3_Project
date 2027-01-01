from pathlib import Path
exec(Path(__file__).with_name('chosen.py').read_text())
patch('route-run.hpp','bool history=false;', 'U variant=0;bool history=false;')
patch('engine.hpp','auto writable=disposable.empty()?Out{}:disposable.subspan(gaps.offset,left);','''auto writable=disposable.empty()?Out{}:disposable.subspan(gaps.offset,left);
        if constexpr(requires{base.api.variant;}){
            if(disposable.empty() && (base.api.variant==2 || (past && base.api.variant==3)))
                writable={residualBytes.get(),left};
        }''')
patch('schedule.hpp','if(b.length>j.borrow.length)j.borrow=b,past=true;', '''U arm=w.base.api.variant;
                    U threshold=arm==4?262144:arm==5?524288:arm==6?1048576:0;
                    if(b.length>j.borrow.length+threshold)j.borrow=b,past=true;''')
main=main.replace('need(arm<=1);','need(arm<=6);api.variant=arm;')
(dst/'reduce.cpp').write_text(main)
