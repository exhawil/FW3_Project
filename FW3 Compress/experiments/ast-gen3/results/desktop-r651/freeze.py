from pathlib import Path
import difflib,sys
lab=Path(__file__).resolve().parent
base,new=map(Path,sys.argv[1:3])
results=[]
for f in sorted(base.glob('*.hpp')):
    target=new/f.name
    if target.read_bytes()==f.read_bytes():continue
    assert f.name in ['resident.hpp','schedule.hpp','stream.hpp']
    results.extend(difflib.unified_diff(f.read_text().splitlines(True),target.read_text().splitlines(True),fromfile='a/'+f.name,tofile='b/'+f.name,n=3))
# Store as an actual patch with a binary-safe newline convention.
(lab/'R663.patch').write_bytes(''.join(results).encode())
