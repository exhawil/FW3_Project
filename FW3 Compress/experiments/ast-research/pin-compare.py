"""Separate scheduling mix from the cost of the same frame on one core class."""
from pathlib import Path
from statistics import median
from collections import defaultdict
import csv, sys

root=Path(sys.argv[1])
def report(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        rows=list(csv.DictReader(f))
    assert len(rows)==22776
    values=defaultdict(list)
    for r in rows:
        if r['op']!='e' or int(r['trial'])<0:
            continue
        cpu=int(r['cpu'])
        assert cpu==int(r['end_cpu']) and (cpu>=12)==(r['eff']=='0')
        values[int(r['set']),int(r['mode']),int(r['frame']),cpu>=12].append(int(r['cycles']))
    for s in (1,2):
        for m in range(3):
            for j in range(146):
                assert sum(len(values[s,m,j,e]) for e in (False,True))==12
        for e in (False,True):
            # Keep the same frame set across all three lanes. Sparse strata
            # exclude slowly finishing lanes and are not full-workload times.
            frames=[j for j in range(146) if min(len(values[s,m,j,e]) for m in range(3))>=2]
            assert frames
            v=[[median(values[s,m,j,e]) for j in frames] for m in range(3)]
            print(i,s,'E' if e else 'P',len(frames),end=' ')
            for m,b in ((1,0),(2,0),(2,1)):
                print(round(100*(sum(v[m])/sum(v[b])-1),3),
                      sum(x<y for x,y in zip(v[m],v[b])),end=' ')
            print()
for i in (1851,1853,1856):
    report(i)
