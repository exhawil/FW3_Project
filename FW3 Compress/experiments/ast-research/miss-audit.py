import csv,sys
from pathlib import Path
from collections import Counter

path=Path(sys.argv[1])
def read(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
base=read(1815)[::4]
data=read(path.stem)
full=path.stem=='1833'
assert full or path.stem=='1832'
width=36 if full else 24
assert len(base)==292 and len(data)==width*len(base)
if full:
    assert [r for r in data if r['policy']!=2]==read(1832)
it=iter(data)
excluded=0
for a in base:
    total=Counter()
    for i in range(width):
        r=next(it)
        assert (r['policy'],r['band'])==divmod(i,12)
        assert all(a[k]==r[k] for k in ('set','frame','raw','packed'))
        assert r['repeat']+r['left']+r['right']+r['miss']==r['probes']
        assert r['miss']>=r['consumed'] and r['streak']<=r['plain']<=r['miss']
        assert r['fromLeft']+r['fromRight']>=r['consumed']
        total.update(r)
    if not full and total['probes']==0:
        assert a['set']==1
        excluded+=1
        continue
    assert total['probes']==a['probes'] and total['repeat']==a['reps'] and total['back']==a['before'],(a['set'],a['frame'],total['probes'],a['probes'])
    assert total['left']+total['right']==a['hits']-a['reps']
    assert sum(total[k] for k in ('fromLeft','fromRight','hitOrigin','fillOrigin','unknown'))==a['hits']-a['reps']
    assert total['unknown']==0
print('frames outside instrumented policies',excluded)
for s in (1,2):
    for policy in (-1,0,1,2):
        f=[r for r in data if r['set']==s and policy in (-1,r['policy'])]
        for b in (-1,*range(12)):
            v=Counter()
            for r in f:
                if b in (-1,r['band']):v.update(r)
            if not v['probes']:continue
            def share(k,by):return round(v[k]*100/max(1,v[by]),3)
            print(s,policy,b,*[v[k] for k in ('probes','miss','plain','consumed','fromLeft','fromRight','recovered','streak')],
                share('miss','probes'),share('consumed','miss'),share('plain','miss'))
