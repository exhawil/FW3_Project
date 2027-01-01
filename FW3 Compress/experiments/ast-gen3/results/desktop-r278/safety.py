from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'candidate.py').read_text())
(dst/'safety.cpp').write_text((lab/'safety.cpp').read_text())
(lab/'safety.ps1').write_text((lab/'candidate.ps1').read_text().replace('candidate.cpp','safety.cpp').replace('candidate.exe','safety.exe'))
