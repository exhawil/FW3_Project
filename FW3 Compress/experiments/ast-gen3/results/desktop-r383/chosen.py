from pathlib import Path
exec(Path(__file__).with_name('probe.py').read_text())
for f in ['route-run.hpp','engine.hpp']:
    patch(f,'    View whole;\n    U arm=0;', '    bool history=false;')
patch('schedule.hpp','return {width,api.whole,api.arm,api.fringe};','return {width,api.history,api.fringe};')
patch('schedule.hpp','    U arm=0;\n','')
patch('schedule.hpp','Scout& scout,U mode','Scout& scout,bool enabled')
patch('schedule.hpp','!mode || !scout.slots','!enabled || !scout.slots')
patch('schedule.hpp','arm=mode;gain=amount;', 'gain=amount;')
patch('schedule.hpp','U step=arm==1?263:arm==2?1021:arm==3?2039:arm==4?4093:arm==5?1021:2039;', 'U step=1021;')
patch('schedule.hpp','if(b.length>=(arm>=5?65536:4096))step=263;', 'if(b.length)step=263;')
patch('window.hpp','width.arm','width.history')
main=main.replace('need(arm<=6);api.predict=api.word=api.fringe=true;api.whole=x;api.arm=arm;', 'need(arm<=1);api.predict=api.word=api.fringe=true;api.history=arm!=0;')
key='    if(dir==L"longwords"){'
assert main.count(key)==1 and 'api.history=' in main
main=main.replace(key,(lab/'panels.inc').read_text()+'\n'+key)
(dst/'chosen.cpp').write_text(main)
