from pathlib import Path
import csv,statistics as st,itertools as it,collections,heapq
lab=Path(__file__).resolve().parent
def groups(path):
    data=collections.defaultdict(list)
    for r in csv.DictReader(path.open()):
        v={k:int(x) for k,x in r.items()}
        data[(v['window'],v['idx'])].append(v)
    for (w,i),g in data.items():
        r=g[0].copy();n=r['raw']
        assert len(g)==4 and len(set(j['bytes'] for j in g))==1
        r.update(ms=st.median((j['end']-j['start'])*1e3/j['freq'] for j in g),
            cy=st.median(j['cycles']/n for j in g),unit=r['estimate']/n,
            dup=r['local']/n,ratio=r['bytes']/n,work=max(0,n-r['local']))
        yield r
def panels(names):
    return [list(groups(next(lab.glob(f'D56[15]/{p}-20.csv')))) for p in names]
def windows(panel):
    return [[r for r in panel if r['window']==i] for i in sorted(set(r['window'] for r in panel))]
def slack(g,f,t=20):
    q=[0.]*t
    for j in sorted(g,key=f,reverse=True):
        heapq.heapreplace(q,q[0]+j['ms'])
    return max(q)-st.mean(q)
names='02-medium inverted 01-easy libraries managed history 03-hard original'.split()
if __name__=='__main__':
    for p,g in zip(names,panels(names)):
        print(p,len(g))
        for w in windows(g):
            print('slack',*[round(slack(w,lambda r:r[k]),2) for k in ('estimate','raw','work','ms')])
            for r in sorted(w,key=lambda x:x['end'],reverse=True)[:3]:
                print(*[round(r[k],2) for k in 'idx ordinal ms cy unit dup ratio prior d4 d8 repeat words zero high profile'.split()])
