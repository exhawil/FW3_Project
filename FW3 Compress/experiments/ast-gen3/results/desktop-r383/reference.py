# Apply only the adopted R416 changes to the R382 reference headers.
from pathlib import Path
import runpy,subprocess,sys
lab=Path(__file__).resolve().parent
out=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r329/reference.py'))
# Normalize generated headers for git apply even on Windows with autocrlf.
for p in [out/f for f in ('engine.hpp', 'plan.hpp', 'resident.hpp', 'route-run.hpp', 'schedule.hpp', 'stream.hpp', 'window.hpp')]:
    p.write_bytes(p.read_bytes().replace(b'\r\n',b'\n'))
patch=(lab/'R416.patch').read_bytes().replace(b'\r\n',b'\n')
subprocess.run(['git','apply','--no-index','--whitespace=nowarn','-'],cwd=out,input=patch,check=True)
for p in [out/f for f in ('engine.hpp', 'plan.hpp', 'resident.hpp', 'route-run.hpp', 'schedule.hpp', 'stream.hpp', 'window.hpp')]:
    p.write_text(p.read_text())
