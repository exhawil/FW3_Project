import csv,sys
from pathlib import Path
from statistics import median
root=Path(sys.argv[1])
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
it=iter(read(1946))
for s in (1,2):
    base=[r for r in read(1938) if r['set']==s and r['trial']==0 and r['mode']==0]
    values={}
    for g in base:
        i=g['frame']
        for t in range(-1,4):
            for j in range(4):
                m=(i+t+1+j)%4
                r=next(it)
                assert (r['set'],r['frame'],r['trial'],r['mode'])==(s,i,t,m)
                assert all(r[k]==g[k] for k in ('parts','expanded','packed'))
                assert 0<=r['bypass']<=r['expanded'] and r['ns']>0 and r['source']>0
                if not m:assert r['source']==g['source'] and r['prep']==0
                if m==1:assert r['source']<=g['source']+r['parts']
                if t>=0:assert all(r[k]==values[i,-1,m][k] for k in ('source','bypass','runs','prep'))
                values[i,t,m]=r
    def sums(m,k):
        return [sum(values[g['frame'],t,m][k] for g in base) for t in range(4)]
    print('class',s)
    for m in range(4):
        total,bypass,runs,prep=[sums(m,k)[0] for k in ('source','bypass','runs','prep')]
        a=sums(m,'ns')
        print(m,total,total-sums(0,'source')[0],bypass,runs,round(prep/1e6,3),round(median(a)/1e6,3),
              round(median([100*(x/y-1) for x,y in zip(a,sums(0,'ns'))]),3))
assert next(it,None) is None
