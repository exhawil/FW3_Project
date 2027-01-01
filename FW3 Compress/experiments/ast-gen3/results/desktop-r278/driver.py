from pathlib import Path
import sys,runpy
here=Path(__file__).resolve().parent
base=here.parent/'desktop-r260'
scratch=Path(sys.argv[1]).resolve()
kind=sys.argv[2]
assert kind in ('bench','clean')
# Replay the R277 builder without rewriting any frozen files.
write=Path.write_text
def safe(f,s,*a,**kw):
    if f.parent==base:
        assert f.read_text().strip()==s.strip()
        return len(s)
    return write(f,s,*a,**kw)
Path.write_text=safe
try:runpy.run_path(str(base/'reference.py'))
finally:Path.write_text=write
s=(scratch/'reference.cpp').read_text()
s=s.replace('arm && depth==4','depth==4')
s=s[:s.index('        if(expected.empty())')]+s[s.index('        std::fill(result.begin()'):]
if kind=='bench':
    original=(base/'bench.cpp').read_text()
    s=s.replace('int wmain(',original[original.index('static unsigned variant;'):original.index('int wmain(')]+'int wmain(')
    team=original[original.index('    setTrial=(decltype'):original.index('    Pool<RouteBase> decoder')]
    s=s.replace('        need(arm<=1);','        need(arm<=5);variant=arm;')
else:
    original=(base/'plain.cpp').read_text()
    team=original[original.index('    RouteApi reference'):original.index('    Pool<RouteBase> decoder')]
    s=s.replace('        need(arm<=1);','        need(arm<=1);auto& team=arm?current:baseline;')
s=s[:s.index('    Pool<RouteBase> team')]+team+s[s.index('    Pool<RouteBase> decoder'):]
(scratch/(kind+'.cpp')).write_text(s)
(here/(kind+'.ps1')).write_text((base/'reference.ps1').read_text().replace('reference.cpp',kind+'.cpp').replace('reference.exe',kind+'.exe'))
