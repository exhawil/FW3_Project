# Apply only the adopted code to the R277 resident reference in a new scratch tree.
from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
if dst.exists() and any(dst.iterdir()):raise ValueError('expected an empty scratch directory')
sys.argv.append('clean')
driver=(lab/'driver.py').read_text()
exec(driver[:driver.index("s=(scratch/'reference.cpp')")])
def patch(f,a,b):
    s=(dst/f).read_text()
    assert s.count(a)==1,a
    (dst/f).write_text(s.replace(a,b))
code=(lab/'select.py').read_text()
exec(code[code.index("patch('plan.hpp'"):code.index("s=(dst/'suite.cpp')")])
code=(lab/'candidate.py').read_text()
exec(code[code.index("patch('route-run.hpp'"):code.index("s=(dst/'select.cpp')")])
