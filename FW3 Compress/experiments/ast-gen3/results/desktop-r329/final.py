from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'gate.py').read_text())
patch('engine.hpp','U width=0,mode=0;', 'U width=0;\n    bool adaptive=false;')
patch('engine.hpp','inline bool repeated(View x,U goal){','inline bool repeated(View x){\n    if(x.size()<64)return false;')
patch('engine.hpp','v && v==cell && !--goal','v && v==cell')
patch('engine.hpp','if(base.api.fringe && (base.api.fringe<=2 || fringe::repeated(x,base.api.fringe==3?1:4)))','if(base.api.fringe && fringe::repeated(x))')
patch('route-run.hpp','unsigned fringe=0;', 'bool fringe=false;')
patch('stream.hpp','budget.mode && (budget.mode==1 || fringe::repeated(x,budget.mode==4?4:1))','budget.adaptive && fringe::repeated(x)')
s=(dst/'candidate.cpp').read_text()
s=s.replace('    if(dir==L"longwords")',(lab/'sample.inc').read_text()+'\n    if(dir==L"longwords")')
(dst/'final.cpp').write_text(s)
