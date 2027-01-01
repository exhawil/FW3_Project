from pathlib import Path
import sys,subprocess
out=Path(sys.argv[1])
lab=Path(__file__).resolve().parent
subprocess.run([sys.executable,'-X','utf8',str(lab/'candidate.py'),str(out)],check=True)
p=out/'archive.cpp'
s=p.read_text()
assert s.count("workers>=4?std::min(8u,workers):1u;")==1
p.write_text(s.replace("workers>=4?std::min(8u,workers):1u;","workers>=4?4u:1u;"))
