from pathlib import Path
from statistics import median as med
import sys,csv
root=Path(sys.argv[1])
totals=[[],[]]
for p in sorted(root.glob('0*.csv')):
    rows=list(csv.DictReader(p.open()))
    assert len(rows)==10
    pair=[[r for r in rows if r['arm']==j] for j in '01']
    for i,a in enumerate(pair):
        assert [int(r['trial']) for r in a]==[-1,0,1,2,3]
        assert all(int(r['verified'])==610000000 for r in a)
        assert len(set(r['bytes'] for r in a))==1
        totals[i].append(a[1:])
    print(p.stem)
    for k in ('bytes','pack_ms','unpack_ms','pack_peak','unpack_peak','pack_cpu_ms','unpack_cpu_ms'):
        divisor=1048576 if k.endswith('_peak') else 1
        x,y=[[float(r[k])/divisor for r in a[1:]] for a in pair]
        print(k,round(med(x),3),round(med(y),3),round(100*(1-med(y)/med(x)),3),sum(a>b for a,b in zip(x,y)))
assert len(totals[0])==4
for k in ('bytes','pack_ms','unpack_ms','pack_cpu_ms','unpack_cpu_ms'):
    x,y=[sum(med(float(r[k]) for r in a) for a in panels) for panels in totals]
    print('sum_of_medians',k,round(x,3),round(y,3),round(100*(1-y/x),3))
