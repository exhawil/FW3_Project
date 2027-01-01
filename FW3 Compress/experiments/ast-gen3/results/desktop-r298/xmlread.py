from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'crossread.py').read_text())
s=(dst/'crossread.cpp').read_text().replace('L"PolicyDefinitions":L"System32"','L"PolicyDefinitions":L"System32/DriverStore/FileRepository"')
s=s.replace('if(!wide && p.parent_path()!=base)continue;','')
(dst/'xmlread.cpp').write_text(s)
