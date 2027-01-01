from pathlib import Path
import runpy,sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r558/fresh.py'))
s=(dst/'fresh.cpp').read_text()
base=(dst/'chosen.cpp').read_text()
s=s[:s.index('int wmain')]+base[base.index('int wmain'):]
assert 'need(arm<=1);api.strata=arm!=0;' in s
s=s.replace('need(arm<=1);api.strata=arm!=0;', '''need(arm<=9);
        auto mode=(void(*)(unsigned))GetProcAddress(api.active.mod,"QuantMode");
        need(mode);mode(arm);''')
(dst/'sweep.cpp').write_text(s)
