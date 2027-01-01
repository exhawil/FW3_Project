from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
exec((lab/'empty.py').read_text())
patch('route-run.hpp','    bool omit=false;\n','')
patch('engine.hpp','bool empty=base.api.omit && len==','bool empty=len==')
s=(dst/'extra.cpp').read_text()
(dst/'selected.cpp').write_text(s)
