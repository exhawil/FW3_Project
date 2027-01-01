from pathlib import Path
from statistics import median
import csv,sys
path=Path(sys.argv[1])
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
exp=int(path.stem)
data=rows(exp)
it=iter(data)
if exp in (1801,1810):
    modes=[0,1,2,3,4,5,8,9,10,11,12,13] if exp==1801 else [0,1,2,3,4,5,6,8,9,10,11,12,13,14]
    for a in rows(1680)[::26][:292]:
        for m in modes:
            r=next(it)
            assert r['mode']==m and all(a[k]==r[k] for k in ('set','frame','count','parts'))
            assert 0<=r['small']<=r['count'] and 0<=r['shortgap']<=r['count']
            if m==0:b=r
            assert all(r[k]==b[k] for k in ('small','shortgap','high'))
    for s in (1,2):
        a=[r for r in data if r['set']==s]
        base=a[::len(modes)]
        total=sum(r['count'] for r in base)
        print(s,total,*[round(100*sum(r[k] for r in base)/total,3) for k in ('small','shortgap')])
        print(sorted((round(sum(r['ns'] for r in a if r['mode']==m)/1e6,3),m) for m in modes))
elif exp==1812:
    for a in rows(1810)[::14]:
        last=0
        for m in range(1,7):
            r=next(it)
            assert r['mode']==m and all(a[k]==r[k] for k in ('set','frame','count','parts'))
            if m==1:assert r['hit']==a['small']
            else:
                assert last<=r['hit']<=a['small']
                last=r['hit']
            assert 0<=r['missruns']<=r['count']-r['hit']
            assert abs(2*r['missruns']-r['flips'])<=2*r['parts']
    for s in (1,2):
        for m in range(1,7):
            f=[r for r in data if (r['set'],r['mode'])==(s,m)]
            total=sum(r['count'] for r in f)
            print(s,m,*[round(100*sum(r[k] for r in f)/total,3) for k in ('hit','flips','missruns')])
else:raise ValueError(exp)
assert next(it,None) is None
