from pathlib import Path
import runpy,subprocess,sys
lab=Path(__file__).resolve().parent
dst=Path(sys.argv[1]).resolve()
runpy.run_path(str(lab.parent/'desktop-r632/reference.py'))
files=[dst/f for f in ('resident.hpp','schedule.hpp','stream.hpp')]
for p in files:p.write_bytes(p.read_bytes().replace(b'\r\n',b'\n'))
delta=(lab/'R663.patch').read_bytes().replace(b'\r\n',b'\n')
subprocess.run(['git','apply','--no-index','--whitespace=nowarn','-'],cwd=dst,input=delta,check=True)
for p in files:p.write_text(p.read_text())
