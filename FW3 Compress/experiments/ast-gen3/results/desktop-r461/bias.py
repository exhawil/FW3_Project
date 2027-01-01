from pathlib import Path
exec(Path(__file__).with_name('compact.py').read_text())
patch('schedule.hpp','j.plan.weight+=8*weight(j.raw);','j.plan.weight+=bias*weight(j.raw);')
patch('schedule.hpp','    bool compactRank=true;','    U bias=0;\n    bool compactRank=true;')
main=main.replace('need(arm<=1);team.compactRank=arm!=0;', 'need(arm<=4);team.compactRank=arm!=0;team.bias=arm==1?8:arm==2?16:arm==3?24:32;')
(dst/'bias.cpp').write_text(main)
