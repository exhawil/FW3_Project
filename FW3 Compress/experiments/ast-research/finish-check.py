from pathlib import Path
import csv,sys,runpy
from statistics import median
tail=runpy.run_path(str(Path(__file__).with_name("finish-tail.py")))
def rows(path):
    with path.open(encoding="utf-8-sig") as f:return list(csv.DictReader(f))
path=Path(sys.argv[1])
run=int(path.stem)
samples=rows(path)
it=iter(samples)
base=rows(path.with_name('1765.csv'))
print('id wall busy slack tail barrier Mcycles migrate plan avgStart lastStart drain delta wins')
assert run in (1780,1789,1790)
sets=('01-easy','02-medium','mixed') if run==1780 else ('01-easy','02-medium','03-hard','04-random','mixed','four')
if run==1790:sets=('mixed','four','cluster','reverse','shuffle')
for idx,name in enumerate(sets):
    n=51 if name=='mixed' else 146
    first=None
    arms=8 if run==1780 else 4
    stats=[[] for _ in range(arms)]
    for t in range(-1,8 if run==1780 else 12):
        for j in range(arms):
            m=(max(t,0)+((j+1)//2 if j%2 else arms-j//2))%arms
            g=[next(it) for i in range(n)]
            for i,r in enumerate(g):
                assert (r['layout'],int(r['trial']),int(r['mode']),int(r['codec']),r['op'],int(r['frame']))==(name,t,m,1765,'d',i)
                assert int(r['cycles'])>0 and 0<=int(r['worker'])<(14 if m&4 else 20)
                if run==1780 and m&2:assert r['cpu']==r['end_cpu']
                if name in ('01-easy','02-medium','03-hard','04-random'):
                    b=base[idx*146+i]
                    assert all(r[k]==b[k] for k in ('raw','packed'))
                elif name=='four':
                    b=base[(i%4)*146+i//4]
                    assert all(r[k]==b[k] for k in ('raw','packed'))
            key=[(r['raw'],r['packed'],r['tag']) for r in g]
            if first is None:first=key
            assert key==first
            if t>=0:stats[m].append(tail['metric'](g))
    print(name)
    if name=='four':four=first
    if name in ('cluster','reverse','shuffle'):
        assert sorted(first)==sorted(four)
        cluster=sorted(range(n),key=lambda j:(j%4,j))
        if name=='cluster':assert first==[four[j] for j in cluster]
        elif name=='reverse':assert first==[four[j] for j in reversed(cluster)]
        else:assert first!=four
    for m,v in enumerate(stats):
        d=[100*(a[0]/b[0]-1) for a,b in zip(v,stats[0])]
        print(m,tail['report'](v),round(median(d),2),sum(x<0 for x in d))
assert next(it,None) is None
print('verified',len(samples))
