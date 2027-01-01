from pathlib import Path
from statistics import median
import csv,sys
root=Path(sys.argv[1])
def rows(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:float(v) if k in ('encode','decode','train') else int(v) for k,v in row.items()} for row in csv.DictReader(f)]
a,b=iter(rows(1967)),iter(rows(1968))
for s in (1,2):
    base=[r for r in rows(1965) if r['mode']==5 and r['trial']==0 and r['set']==s]
    records={}
    modes=(5,8,9,10)
    for g in base:
        i=g['frame']
        for t in range(-1,5):
            for j in range(4):
                m=modes[(j+i+t+1)%4]
                x,y=next(a),next(b)
                assert (x['set'],x['frame'],x['trial'],x['mode'])==(s,i,t,m)
                assert all(x[k]==y[k] for k in x if k not in ('train','encode','decode'))
                assert all(x[k]==g[k] for k in ('source','expanded','parts','packed'))
                if m==5:assert all(x[k]==g[k] for k in ('wire','mixed'))
                if t>=0:assert all(x[k]==records[i,-1,m][0][k] for k in ('wire','mixed'))
                assert min(x['encode'],x['decode'],y['encode'],y['decode'])>0
                records[i,t,m]=(x,y)
    for test in range(2):
        def sums(m,k):return [sum(records[g['frame'],t,m][test][k] for g in base) for t in range(5)]
        print(s,1967+test)
        for m in modes:
            print(m,sums(m,'wire')[0]-sums(m,'source')[0],sums(m,'mixed')[0],end=' ')
            for k in ('encode','decode'):
                vals=sums(m,k)
                print(round(median(vals)/1000,3),round(median([100*(x/y-1) for x,y in zip(vals,sums(5,k))]),3),end=' ')
            print()
assert next(a,None) is None and next(b,None) is None
ties,=rows(1969)
assert ties==dict(methods=6,exhaustive=sum(11**j for j in range(6)),large=260,capacity=2048)
