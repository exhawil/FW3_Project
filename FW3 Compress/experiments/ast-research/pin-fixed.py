"""Confirm the fixed encoder's packets and the six-order P-core measurements."""
import csv, sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
def read(n):
    with path.with_name(f'{n}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(x) for k,x in r.items()} for r in csv.DictReader(f)]
base=read(1818)
fixed=read(1860)
oracle={r['frame']:r for r in read(1857) if r['mode']==5 and not r['pass']}
assert len(base)==len(fixed)==584 and len(oracle)==146
for a,b in zip(base,fixed):
    assert b['identical']==1 and all(a[k]==b[k] for k in ('set','frame','raw','tag','probes'))
    assert b['packed']==(oracle[b['frame']]['packed'] if b['set']==2 else a['packed'])
print('verified frames',len(fixed),'size',sum(r['packed'] for r in fixed),'rejected',sum(r['probes'] for r in fixed))
if path.stem=='1860':sys.exit()
rows=read(1861)
assert len(rows)==6132
order=((0,1,2),(1,2,0),(2,0,1),(2,1,0),(1,0,2),(0,2,1))
it=iter(rows)
index={}
for old,new in zip(base,fixed):
    s=old['set']
    if s>2:continue
    i=old['frame']
    for t in range(-1,6):
        for j,m in enumerate(order[(i+t+1)%6]):
            r=next(it)
            ref=new if m==1 else old
            assert (s,i,ref['raw'],ref['packed'],t,j,m)==tuple(r[k] for k in ('set','frame','raw','packed','pass','pos','mode'))
            assert min(r[k] for k in ('enc','dec','ec','dc'))>0
            index[s,i,t,m]=r
assert next(it,None) is None
for label,frames in (('easy',[(1,i) for i in range(146)]),('medium',[(2,i) for i in range(146)]),
                     ('changed',[(2,i) for i in range(146) if oracle[i]['changed']]),
                     ('regular',[(2,i) for i in range(146) if not oracle[i]['changed']])):
    for k in ('enc','ec','dec','dc'):
        v=[[median(index[s,i,t,m][k] for t in range(6)) for s,i in frames] for m in (0,1,2)]
        totals=[sum(a)/1e6 for a in v]
        print(label,k,len(frames),*[round(x,3) for x in totals],
              *[round(100*(totals[1]/totals[m]-1),3) for m in (0,2)],
              *[sum(x<y for x,y in zip(v[1],v[m])) for m in (0,2)])
