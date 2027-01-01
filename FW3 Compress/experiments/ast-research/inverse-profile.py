"""Validate the full uninstrumented and split inverse timings."""
import csv,sys
from statistics import median
from pathlib import Path

path=Path(sys.argv[1])
with path.open(newline="") as f: rows=list(csv.DictReader(f))
assert [(int(r['block']),int(r['mode']),int(r['trial'])) for r in rows]==[
    (i,m,t) for i in range(146) for m in (420,488) for t in range(3)]
for mode in (420,488):
    cases=[r for r in rows if int(r["mode"])==mode]
    for i in range(0,len(cases),3):
        assert len({tuple(list(r.values())[:15]) for r in cases[i:i+3]})==1
    totals={k:sum(int(r[k]) for r in cases[::3]) for k in list(cases[0])[2:15]}
    assert totals['raw']==610000000
    assert totals['packed']==(245639380 if mode==420 else 236903369)
    assert totals['empty']+totals['single']+totals['multiple']==totals['windows']
    times={k:round(sum(median(float(r[k]) for r in cases[i:i+3]) for i in range(0,len(cases),3))/1000,3)
           for k in list(cases[0])[-4:]}
    print(mode,totals,times)
    if mode==488:
        for k in ['empty','single','multiple','rejected','overlap','cross','pairs']:
            print(k,round(100*totals[k]/totals["windows" if k in ["empty","single","multiple"] else "hits"],3))
