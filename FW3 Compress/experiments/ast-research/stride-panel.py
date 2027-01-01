from pathlib import Path
from statistics import median
from collections import defaultdict
import sys,csv
path=Path(sys.argv[1])
def groups(p):
    g=defaultdict(list)
    with p.open(encoding="utf-8-sig") as f:
        for r in csv.DictReader(f):g[int(r['file']),int(r['frame'])].append(r)
    return g
run=int(path.stem)
old=groups(path.with_name(str(run-18 if 1842<=run<=1846 else run-53 if 1824<=run<=1828 else run-20 if 1771<=run<=1775 else 1740 if run==1755 else run-17)+'.csv'))
new=groups(path)
assert new.keys()==old.keys()
totals=[0]*6
for k,v in new.items():
    assert len(v)==21
    # The driver rotates by the argv position of the file, starting at 4.
    assert [(int(r['trial']),int(r['mode'])) for r in v]==[(t,(m+4+sum(k)+t+1)%3) for t in range(-1,6) for m in range(3)]
    for i in range(3):
        ref=next(r for r in old[k] if int(r['mode'])==(2 if i or run>=1771 else 0))
        arm=[r for r in v if int(r['mode'])==i]
        assert all(r[f]==ref[f] for r in arm for f in ('raw','votes','tag','packed'))
        for j,f in enumerate(('enc','dec')):
            totals[2*i+j]+=median(float(r[f]) for r in arm[1:])/1000
print(run,len(new),*[round(x,3) for x in totals])
