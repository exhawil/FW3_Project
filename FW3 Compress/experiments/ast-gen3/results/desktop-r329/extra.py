from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'even.py').read_text())
s=(dst/'even.cpp').read_text()
s=s.replace('if(dir==L"original"', 'if(dir==L"nci" || dir==L"samba" || dir==L"osdb" || dir==L"original"',1)
(dst/'extra.cpp').write_text(s)
