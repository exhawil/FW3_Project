# Apply only the adopted R382 changes to the R328 reference headers.
from pathlib import Path
import runpy,subprocess,sys
lab=Path(__file__).resolve().parent
out=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r298/reference.py'))
# Normalize generated headers for git apply even on Windows with autocrlf.
for p in [out/f for f in ('engine.hpp','schedule.hpp','stream.hpp','route-run.hpp','window.hpp')]:
    p.write_bytes(p.read_bytes().replace(b'\r\n',b'\n'))
patch=(lab/'R382.patch').read_bytes().replace(b'\r\n',b'\n')
subprocess.run(['git','apply','--no-index','--whitespace=nowarn','-'],cwd=out,input=patch,check=True)
for p in [out/f for f in ('engine.hpp','schedule.hpp','stream.hpp','route-run.hpp','window.hpp')]:
    p.write_text(p.read_text())
