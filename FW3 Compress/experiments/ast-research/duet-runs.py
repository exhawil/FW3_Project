import csv,sys
from pathlib import Path
from collections import defaultdict

path=Path(sys.argv[1])
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]

data=rows(path.stem)
groups=defaultdict(list)
for r in data:
    groups[r['set'],r['frame']].append(r)
for a,b in zip(rows(1776),rows(1777),strict=True):
    f=groups.pop((a['set'],a['frame']),[])
    assert len(f)%3==0
    assert sum(r['count'] for r in f[::3])==b['commands']
    assert sum(r['control'] for r in f[::3])==(a['seq'] if a['type'] in (238,239) else 0)
    for i,r in enumerate(f):
        assert r['periods']==[0,1,4][(i//3+i%3)%3] and r['section']==i//3
        assert all(r[k]==f[3*(i//3)][k] for k in ('count','control'))
        assert 0<=r['copied']<=r['count'] and r['packed']>=2 and min(r['enc'],r['dec'])>=0
        if not r['periods']:assert not r['copied']
assert not groups
for s in (1,2):
    for m in (0,1,4):
        f=[r for r in data if r['set']==s and r['periods']==m]
        winners=[r for r in f if r['packed']<r['control']]
        print(s,m,len(f),*[sum(r[k] for r in f) for k in ('count','control','packed','copied')],
              len(winners),sum(r['control']-r['packed'] for r in winners),
              max((r['count'] for r in winners),default=0),
              *[round(sum(r[k] for r in f)/1e6,3) for k in ('enc','dec')])
for m in (0,1,4):
    d=[r['control']-r['packed'] for r in data if r['periods']==m and 0<r['count']<=32]
    print(m,len(d),sum(x>0 for x in d),sum(x<0 for x in d),sum(d))
