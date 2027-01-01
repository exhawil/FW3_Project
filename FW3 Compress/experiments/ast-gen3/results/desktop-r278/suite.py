from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'maps.py').read_text())
s=(dst/'maps.cpp').read_text()
s=s.replace('    if(dir==L"images"',(lab/'generated.inc').read_text()+'\n    if(dir==L"images"')
(dst/'suite.cpp').write_text(s)
(lab/'suite.ps1').write_text((lab/'maps.ps1').read_text().replace('maps.cpp','suite.cpp').replace('maps.exe','suite.exe'))
