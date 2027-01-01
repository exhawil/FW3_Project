from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1])
exec((lab/'final.py').read_text())
s=edit((dst/'final.cpp').read_text(),'arm && depth==4','arm && depth==4 && width>=16')
(dst/'bounded.cpp').write_text(s)
(lab/'bounded.ps1').write_text((lab/'rank.ps1').read_text().replace('rank.cpp','bounded.cpp').replace('rank.exe','bounded.exe'))
