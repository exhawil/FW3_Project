import csv,sys
from pathlib import Path
from statistics import median
from collections import defaultdict

root=Path(sys.argv[1])
def load(path):
    with path.open() as f:
        return list(csv.DictReader(f))
base=load(root.parent/'1138'/'w20.csv')
expected={s:sum(int(r['bytes']) for r in base if r['trial']=='-1' and r['set']==s and r['op']=='e')
          for s in ['short','mixed','medium']}
rows=load(root/'w20.csv')
groups=defaultdict(list)
assert [(r['set'],int(r['trial']),int(r['policy'])) for r in rows]==[
    (s,t,(j+t+1)%6) for s in expected for t in range(-1,6) for j in range(6)]
for r in rows:
    s=r['set']
    m=int(r['policy'])
    assert r['workers']=='20'
    assert int(r['raw'])==(610000000 if s=='medium' else 51*(4<<20))
    if r['same']=='1':
        assert int(r['bytes'])==expected[s]
    if m<2:assert r['same']=='1'
    for k in ('enc','dec','ebusy','dbusy','frames','bytes'):
        assert float(r[k])>0
    groups[s,m].append(r)
print("set policy frames bytes delta enc busy tail prep dec busy tail prep")
for (s,m),group in groups.items():
    assert len({(r['bytes'],r['frames'],r['same']) for r in group})==1
    control=groups[s,0]
    print(s,m,group[0]['frames'],group[0]['bytes'],int(group[0]['bytes'])-expected[s],
          *(round(median(float(r[k]) for r in group[1:]),3)
            for k in ('enc','ebusy','etail','eprep','dec','dbusy','dtail','dprep')))
print("verified",len(rows),"same",sum(int(r['same']) for r in rows))
