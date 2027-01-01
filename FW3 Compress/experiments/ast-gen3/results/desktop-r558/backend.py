# Invoked by dll.ps1 on an isolated copy of the Gen3 sources.
from pathlib import Path
import subprocess,sys
lab=Path(__file__).resolve().parent
root=Path(sys.argv[1]).resolve().parent.parent
if root==(lab.parents[3]/'AST/Gen3').resolve():raise ValueError('Use a fresh scratch directory')
delta=(lab/'R604.patch').read_bytes().replace(b'\r\n',b'\n')
files=[root/s[6:] for s in delta.decode().splitlines() if s.startswith('--- a/')]
assert len(files)==7
for f in files:f.write_bytes(f.read_bytes().replace(b'\r\n',b'\n'))
subprocess.run(['git','apply','--no-index','--whitespace=nowarn','-'],cwd=root,input=delta,check=True)
for f in files:f.write_text(f.read_text())
