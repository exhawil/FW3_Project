from pathlib import Path
import sys,csv
from statistics import median
path=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
data=read(path)
base=read(path.with_name('1864.csv'))[:292]
it=iter(data)
assert len(data)==7008 and len(base)==292
for a in base:
    same=None
    for t in range(3):
        for j in range(8):
            r=next(it)
            assert all(a[k]==r[k] for k in ('set','frame','raw','packed'))
            counts=[r[k] for k in ('visited','sections','commands','residual')]
            if same is None:same=counts
            assert counts==same
            assert int(r['mode'])==(int(a['frame'])+3*t+(7-j if t==1 else j))%8 and int(r['pass'])==t
            assert 0<int(r['slot'])<=int(r['ns'])
            assert int(r['cycles'])>0
for s in (1,2):
    for m in range(8):
        arms=[[r for r in data if (r['set'],r['pass'],r['mode'])==(str(s),str(t),str(m))] for t in range(3)]
        print(s,m,*[round(median(sum(int(r[k]) for r in arm) for arm in arms)/1e6,3) for k in ('slot','command','stream','ns','cycles')])
# The earlier audit identifies which search policy each frame used.
# No content names or baseline labels enter the codec.
groups={}
for r in read(path.with_name('1833.csv')):
    if int(r['probes']):
        key=(r['set'],r['frame'])
        assert groups.setdefault(key,r['policy'])==r['policy']
assert len(groups)==292
for policy in ('0','1','2'):
    part=[r for r in data if groups[r['set'],r['frame']]==policy]
    for m in range(8):
        samples=[[r for r in part if int(r['pass'])==t and int(r['mode'])==m] for t in range(3)]
        print('policy',policy,m,len(samples[0]),*[round(median(sum(int(r[k]) for r in arm) for arm in samples)/1e6,3) for k in ('slot','ns','cycles')])
