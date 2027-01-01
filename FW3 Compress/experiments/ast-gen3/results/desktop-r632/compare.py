from pathlib import Path
import sys,runpy
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r558/fresh.py'))
main=(dst/'fresh.cpp').read_text()
(dst/'compare.cpp').write_text(main)
