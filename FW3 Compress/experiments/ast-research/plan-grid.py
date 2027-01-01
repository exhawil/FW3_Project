import csv,sys
from pathlib import Path
from statistics import median
root=Path(sys.argv[1])
def rows(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:float(v) if k in ('encode','decode','train') else int(v) for k,v in r.items()} for r in csv.DictReader(f)]
traces=iter(rows(1964))
bare=iter(rows(1965))
for s in (1,2):
    control=[x for x in rows(1948) if x['mode']==4 and x['trial']==0 and x['set']==s]
    five={x['frame']:x for x in rows(1959) if x['set']==s}
    results={}
    for f in control:
        i=f['frame']
        for t in range(-1,5):
            for j in range(4):
                m=4+(j+i+t+1)%4
                r,b=next(traces),next(bare)
                assert (s,i,t,m)==(r['set'],r['frame'],r['trial'],r['mode'])
                assert all(r[k]==b[k] for k in b if k not in ('train','encode','decode'))
                assert all(r[k]==f[k] for k in ('parts','expanded','packed','source'))
                if m==4:assert (r['wire'],r['mixed'])==(f['wire'],f['mixed'])
                if m==5:assert r['wire']-r['source']==five[i]['packed']-five[i]['control']
                assert r['removed']<=r['tokens'] and r['skipped']<=r['bytes'] and r['mixed']<=r['calls']
                if t>=0:assert all(r[k]==results[i,-1,m][k] for k in ('calls','bytes','groups','tokens','wire','mixed','records','removed','skipped'))
                results[i,t,m]=dict(r,encode=b['encode'],decode=b['decode'])
    def sums(k,m):return [sum(results[f['frame'],t,m][k] for f in control) for t in range(5)]
    print('class',s)
    for m in (4,6,7,5):
        a={k:sums(k,m)[0] for k in ('wire','source','calls','mixed','groups','tokens','skipped','records')}
        print(m,a['wire']-a['source'],a['calls'],a['mixed'],a['groups'],a['tokens'],a['skipped'],a['records'])
        print('ticks millions',*[round(median(sums(k,m))/1e6,4) for k in ('table','walk','back','emit')])
        print('ms',*[round(median(sums(k,m))/1000,4) for k in ('encode','decode')])
    for m,n in ((4,6),(7,5),(4,7),(6,5)):
        print(m,n,*[round(median([100*(y/x-1) for x,y in zip(sums(k,m),sums(k,n))]),3) for k in ('encode','decode')])
assert next(traces,None) is None and next(bare,None) is None
