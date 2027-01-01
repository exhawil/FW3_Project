"""Check the full matrix before summarizing per-job scheduling times."""
import csv,sys
from pathlib import Path
from collections import defaultdict
from statistics import median
root=Path(sys.argv[1])
groups=defaultdict(list)
sizes={}
with (root.parent/'1135'/'one.csv').open() as f:
    baseline=next(int(r['bytes']) for r in csv.DictReader(f)
                  if r['mode']=='285' and r['set']=='02-medium')
for w in (1,4,8,12,16,20):
    with (root/f'w{w}.csv').open() as f:
        rows=list(csv.DictReader(f))
    methods=3 if w==20 else 1
    expected=[(s,t,(j+t+1)%methods,op,slot)
              for s,n in [('short',51),('mixed',51),('medium',146)]
              for t in range(-1,3) for j in range(1 if t<0 else methods)
              for op in 'ed' for slot in range(n)]
    assert [(r['set'],int(r['trial']),int(r['policy']),r['op'],int(r['slot'])) for r in rows]==expected
    for r in rows:
        assert int(r['workers'])==w
        for k in ('cpu','last_cpu','worker'):
            assert 0<=int(r[k])<w
        key=r['set'],int(r['id'])
        data=int(r['raw']),int(r['bytes']),int(r['profile'])
        assert sizes.setdefault(key,data)==data
        assert 0<=float(r['prep_ms'])<=float(r['start_ms'])<=float(r['end_ms'])<=float(r['wall_ms'])
        groups[w,r['set'],int(r['trial']),int(r['policy']),r['op']].append(r)
assert sum(v[1] for k,v in sizes.items() if k[0]=='medium')==baseline
assert sum(v[0] for k,v in sizes.items() if k[0]=='medium')==610000000
stats={}
for (w,s,t,p,op),rows in groups.items():
    n=len(rows)
    assert sorted(int(r['id']) for r in rows)==list(range(n))
    assert len({r['wall_ms'] for r in rows})==1
    end=[0.0]*w
    total=0.0
    jobs=[[] for _ in range(w)]
    for r in rows:
        i=int(r['worker'])
        a,b=float(r['start_ms']),float(r['end_ms'])
        assert a>=end[i]
        jobs[i].append(b-a)
        total+=b-a
        end[i]=b
        if p==1:assert int(r['slot'])%w==i
    wall=float(rows[0]['wall_ms'])
    prep=float(rows[0]['prep_ms'])
    avg=total/w
    stats[w,s,t,p,op]=(wall,avg,wall-avg,max(end)-sum(end)/w,prep,
                        100*avg/wall,max(map(len,jobs)),min(map(len,jobs)))
def mid(w,s,p,op):
    return list(map(median,zip(*(stats[w,s,t,p,op] for t in range(3)))))
print('set workers policy op first_ms median_ms avg_busy_ms slack_ms tail_ms prep_ms busy_pct max_n min_n')
for s in ['short','mixed','medium']:
    for w in (1,4,8,12,16,20):
        for p in range(3 if w==20 else 1):
            for op in 'ed':
                start=stats.get((w,s,-1,p,op),[0])[0]
                print(s,w,p,op,round(start,3),*(round(v,3) for v in mid(w,s,p,op)))
print('verified round trips',len(groups)//2)
