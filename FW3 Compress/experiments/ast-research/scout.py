from pathlib import Path
from statistics import median
from collections import Counter
import sys,csv

path=Path(sys.argv[1])
def read(name):
    with path.with_name(str(name)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
data=read(path.stem)
base=[a for a in read(1802) if a['pass']==a['mode']==0]
assert len(data)==1168 and len(base)==292
it=iter(data)
small=Counter()
for a in read(1813):
    if a['periods']==0 and 0<a['count']<=32:small[a['set'],a['frame']]+=1
for a in base:
    for t in range(4):
        r=next(it)
        assert r['pass']==t and r['mode']==0
        assert all(a[k]==r[k] for k in ('set','frame','raw','packed','visited','sections','commands','residual'))
        if t==0:previous=r
        assert all(previous[k]==r[k] for k in list(r)[4:6]+['tinyParts','tinyCmd']+list(r)[24:])
        assert 0<=r['tinyTicks']<=r['allTicks']
        assert r['tinyParts']>=small[a['set'],a['frame']]
        assert r['same']+r['before']+r['after']==r['hits']
        assert r['firsthit']<=r['first']<=r['probes']
        assert r['short']<=r['hits']<=r['probes']
for s in (1,2):
    sums=[]
    for t in (1,2,3):
        a=[r for r in data if r['set']==s and r['pass']==t]
        sums.append({k:sum(r[k] for r in a) for k in a[0]})
    v={k:median(a[k] for a in sums) for k in sums[0]}
    print(s,'ms',*[round(v[k]/1e6,4) for k in ('ns','slot','command','tables','tinySetup','tinyStream')])
    print(s,'ticks',v['tinyTicks'],v['allTicks'],round(v['tinyTicks']*100/v['allTicks'],4))
    print({k:v[k] for k in ['tinyParts','tinyCmd','commands','sections']+list(v)[24:]})
