"""Exercise file publication and a separately compiled CPU reader. Lab only."""
from pathlib import Path
from subprocess import run, PIPE, Popen
import sys

exe=Path(sys.argv[1]).resolve()
reader=Path("g4read.exe").resolve()
out=Path("published")
out.mkdir()

def invoke(*args, expected=0):
    p=run(args,stdout=PIPE,stderr=PIPE)
    if p.returncode!=expected:
        raise RuntimeError((p.returncode,p.stdout,p.stderr))

def check(name,path):
    stored=out/(name+" 한글.g4b")
    written=out/(name+" 복원.bin")
    source=path.read_bytes()
    invoke(exe,"pack",path,stored)
    data=stored.read_bytes()
    invoke(reader,"check",stored,path)
    invoke(reader,"unpack",stored,written)
    assert written.read_bytes()==source
    invoke(reader,"unpack",stored,written,expected=1)
    assert written.read_bytes()==source
    invoke(exe,"pack",path,stored,expected=1)
    assert stored.read_bytes()==data
    bad=out/(name+" corrupt.bin")
    damaged=out/(name+" unexpected.bin")
    raw=bytearray(data)
    raw[len(raw)//2]^=32
    with bad.open("xb") as f:
        f.write(raw)
    invoke(reader,"unpack",bad,damaged,expected=1)
    assert not damaged.exists() and path.read_bytes()==source
    print(name,len(source),len(data),"OK")

empty=out/"빈 파일"
empty.touch(exist_ok=False)
check("empty",empty)
for kind,folder in [("jpeg","../Gen4D99/blind"),("edited","../Gen4D79/inputs"),("zip9","../Gen4D79/inputs")]:
    check(kind,Path(folder)/(kind+".bin"))
goal=out/"single writer.bin"
cmd=[reader,"unpack",out/"jpeg 한글.g4b",goal]
ps=[Popen(cmd,stdout=PIPE,stderr=PIPE) for _ in range(4)]
for p in ps: p.communicate()
assert sorted(p.returncode for p in ps)==[0,1,1,1]
assert goal.read_bytes()==(out/"jpeg 복원.bin").read_bytes()
assert not list(out.glob(".g4-*.part"))
print("race 1 created 3 refused 0 partial files")
print("PASS")
