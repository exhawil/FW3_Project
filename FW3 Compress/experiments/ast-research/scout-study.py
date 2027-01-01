from pathlib import Path
import csv,sys
from statistics import median
from collections import defaultdict,Counter

root=Path(sys.argv[1])
series=sys.argv[2:3]==['miss']
if series:del sys.argv[2]
def rows(i):
    with (root/(str(i)+'.csv')).open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))
def pct(a,b):
    return 100*(a/b-1)
def paired(values):
    n=len(values)
    assert all(len(v)==3 and min(v)>0 for v in values)
    for m in (1,2):
        d=[pct(v[m],v[0]) for v in values]
        yield (sum(x<0 for x in d),n,round(median(d),3),round(pct(sum(v[m] for v in values),sum(v[0] for v in values)),3))

def bench():
    data=rows(1839 if series else 1821)
    for s in ('1','2'):
        for layout in ('single','parallel'):
            for op in ('e','d'):
                runs=defaultdict(list)
                for r in data:
                    if (r['set'],r['layout'],r['op'])==(s,layout,op) and int(r['trial'])>=0:
                        runs[int(r['trial']),int(r['mode'])].append(r)
                n=3 if layout=='single' else 6
                for metric in ('cycles','wall','tail'):
                    table=[]
                    for t in range(n):
                        out=[]
                        for m in range(3):
                            a=runs[t,m]
                            assert len(a)==146
                            if metric=='cycles':v=sum(int(r['cycles']) for r in a)
                            if metric=='wall':v=float(a[0]['wall'])
                            if metric=='tail':
                                last=Counter()
                                for r in a:last[r['worker']]=max(last[r['worker']],float(r['stop']))
                                v=max(last.values())-median(last.values())
                            out.append(v)
                        table.append(out)
                    if metric=='tail':
                        if layout=='parallel':print(s,op,'finish spread ms',*[round(median(col),3) for col in zip(*table)])
                    else:print(s,layout,op,metric,*paired(table))

def frames(run=1822):
    if series:run=1840 if run==1822 else 1848
    features={(a['set'],a['frame']):a for a in rows(1815) if a['pass']=='0'}
    assert len(features)==292
    for field in ('enc','ec','dec','dc'):
        d=defaultdict(list)
        for r in rows(run):
            if int(r['pass'])>=0:d[r['set'],r['frame'],int(r['mode'])].append(int(r[field]))
        groups=defaultdict(list)
        for (s,i),a in features.items():
            assert all(len(d[s,i,m])==6 for m in range(3))
            values=[median(d[s,i,m]) for m in range(3)]
            groups[s].append(values)
            groups['all'].append(values)
            if field in ('enc','ec'):
                groups['initial-majority' if int(a['first'])*2>=int(a['probes']) else 'continuation-majority'].append(values)
        for g,v in sorted(groups.items()):print(run,g,field,*paired(v))

def panels():
    ids=range(1841,1847) if series else (1823,1824,1825,1826,1827,1828)
    manifests=(1841 if series else 1823,1524,1700,1607,1717,1740)
    for field in ('enc','dec'):
        allfiles={}
        for i,m in zip(ids,manifests):
            files=rows('hold'+str(m))
            byframe=defaultdict(list)
            for r in rows(i):
                if int(r['trial'])>=0:byframe[int(r['file']),int(r['frame']),int(r['mode'])].append(float(r[field]))
            values=[]
            for j,meta in enumerate(files):
                assert meta['sha256'] not in allfiles
                n=(int(meta['bytes'])+4194303)//4194304
                assert all(len(byframe[j,f,k])==6 for f in range(n) for k in range(3))
                summed=[sum(median(byframe[j,f,k]) for f in range(n))/1000 for k in range(3)]
                allfiles[meta['sha256']]=summed
                values.append(summed)
            print(i,field,*[round(sum(col),3) for col in zip(*values)],*paired(values))
        print('panel total',field,*[round(sum(col),3) for col in zip(*allfiles.values())],*paired(list(allfiles.values())))
for fn in sys.argv[2:]:
    {'bench':bench,'frames':frames,'panels':panels,'eff':lambda:frames(1831)}[fn]()
