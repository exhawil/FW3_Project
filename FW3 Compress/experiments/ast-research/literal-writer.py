import csv,sys
from pathlib import Path
from statistics import median
root=Path(sys.argv[1])
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:float(v) if k in ('train','encode','decode') else int(v) for k,v in r.items()} for r in csv.DictReader(f)]
run=int(sys.argv[2]) if len(sys.argv)>2 else 1947
rows=read(run)
if run==1948:
    for a,b in zip(read(1947),rows,strict=True):
        assert all(a[k]==b[k] for k in ('set','frame','mode','trial','parts','expanded','packed','source','mixed'))
        assert b['wire']==a['wire']-(a['parts'] if a['mode']>=2 else 0)
if run==1949:
    def manifest(p):
        with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
    panel=manifest(root/'hold1949.csv')
    hashes={f['sha256'].lower() for f in panel}
    seen={r['sha256'].lower() for p in root.glob('hold*.csv') if int(p.stem[4:])<1949 for r in manifest(p) if r.get('sha256')}
    assert not hashes&seen and len(hashes)==len(panel)
    summary=[r for r in rows if r['trial'] in (-1,-2) and r['mode']==0]
    assert [r['frame'] for r in summary]==list(range(len(panel)))
    assert all(0<int(f['bytes'])<=4194304 for f in panel)
    print('all',len(panel),sum(int(f['bytes']) for f in panel),sum(r['packed'] for r in summary))
    rows=[r for r in rows if r['trial']!=-2]
it=iter(rows)
for s in ((3,) if run==1949 else (1,2)):
    groups=[r for r in (rows if s==3 else read(1946)) if r['set']==s and r['mode']==0 and r['trial']==0]
    ns={}
    for g in groups:
        i=g['frame']
        for t in range(-1,5):
            for j in range(5):
                r=next(it)
                m=(j+i+t+1)%5
                assert (r['set'],r['frame'],r['trial'],r['mode'])==(s,i,t,m)
                assert all(r[k]==g[k] for k in ('parts','expanded','packed','source'))
                assert 0<=r['mixed']<=r['parts'] and r['wire']>0
                assert min(r[k] for k in ('encode','decode','train'))>0
                if m==0:assert r['wire']==r['source']
                if t>=0:assert all(r[k]==ns[i,-1,m][k] for k in ('wire','mixed'))
                ns[i,t,m]=r
    def sums(m,k):
        return [sum(ns[g['frame'],t,m][k] for g in groups) for t in range(5)]
    print(s,len(groups),sum(g['parts'] for g in groups))
    for m in range(5):
        size=sums(m,'wire')[0]
        print(m,size,size-sums(0,'wire')[0],sums(m,'mixed')[0],end=' ')
        for k in ('encode','decode'):
            a=sums(m,k)
            print(round(median(a)/1000,3),round(median([100*(x/y-1) for x,y in zip(a,sums(0,k))]),3),end=' ')
        print()
assert next(it,None) is None
