import csv,sys
from pathlib import Path
from statistics import median
p=Path(sys.argv[1])
with (p.parent/'1201.csv').open() as f:
    ref={(int(r['frame']),int(r['mode'])):r for r in csv.DictReader(f) if r['set']=='02-medium'}
g={}
with p.open() as f:
    for x in csv.DictReader(f):
        r={k:float(v) if k=='decode_us' else int(v) for k,v in x.items()}
        m=r['mode']
        q=ref[r['frame'],4 if m>=4 else 0]
        for k in ('raw','packed'):assert r[k]==int(q[k])
        if m>=4:assert r['split']==int(q['splits'])
        if m in (0,1,2,4):assert r['direct']==0
        if m<=1:assert not r['fallback']
        g.setdefault((r['workers'],r['trial'],m),[]).append(r)
assert list(g)==[(w,t,(j+t+1)%6) for w in (1,20) for t in range(-1,6) for j in range(6)]
for (w,t,m),rs in g.items():
    assert [r['frame'] for r in rs]==list(range(146))
    assert len({r['decode_us'] for r in rs})==1
    for i,r in enumerate(rs):
        for k in ('direct','fallback','split'):assert r[k]==g[1,-1,m][i][k]
        if m in (3,5):assert r['fallback']+r['direct']==g[w,t,m-1][i]['fallback']
print('verified',sum(map(len,g.values())))
for w in (1,20):
    print(w,'peak MiB',round(max(rs[0]['peak'] for (j,t,m),rs in g.items() if w==j)/(1<<20),1))
    for m in range(6):
        values=[g[w,t,m][0]['decode_us'] for t in range(6)]
        ref=[g[w,t,m-1 if m in (3,5) else 0][0]['decode_us'] for t in range(6)]
        print(m,*(sum(r[k] for r in g[w,0,m]) for k in ('direct','fallback','split')),
              *(round(x/1000,3) for x in (min(values),median(values),max(values))),
              round(100*(median(values)/median(ref)-1),2),sum(a<b for a,b in zip(values,ref)))
