from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1])
exec((lab/'rank.py').read_text())
s=(lab/'plain.cpp').read_text().replace('../desktop-r228/resident-window.hpp','window.hpp')
s=s.replace('need(arm<=1); auto& team=arm?current:baseline;', '''need(arm<=1); auto& team=arm?current:baseline;
        policyId=arm?4:0;''')
(dst/'joined.cpp').write_text(s)
(lab/'joined.ps1').write_text((lab/'rank.ps1').read_text().replace('rank.cpp','joined.cpp').replace('rank.exe','joined.exe'))
