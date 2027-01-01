from pathlib import Path
exec(Path(__file__).with_name('legacy.py').read_text())
for f in ('schedule.hpp',):
    p=dst/f
    p.write_bytes(p.read_bytes().replace(b'\r\n',b'\n'))
import subprocess
subprocess.run(['git','apply','--no-index','--whitespace=nowarn','-'],cwd=dst,input=(lab/'R687.patch').read_bytes().replace(b'\r\n',b'\n'),check=True)
for f in ('schedule.hpp',):
    p=dst/f
    p.write_text(p.read_text())
(dst/'final.cpp').write_text(main)
