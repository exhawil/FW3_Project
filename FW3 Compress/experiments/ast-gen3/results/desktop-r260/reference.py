from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1])
exec((lab/'final.py').read_text())
s=edit((dst/'final.cpp').read_text(),'arm && depth==4','arm && depth==4 && width>=20')
(dst/'reference.cpp').write_text(s)
(lab/'reference.ps1').write_text((lab/'rank.ps1').read_text().replace('rank.cpp','reference.cpp').replace('rank.exe','reference.exe'))
