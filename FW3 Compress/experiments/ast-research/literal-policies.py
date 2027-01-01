from pathlib import Path
from statistics import median
import csv,sys
root=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
def rows(i):
    return [{k:int(v) for k,v in r.items()} for r in read(root/f'{i}.csv')]
a,b,c=map(rows,(1951,1957,1959))
assert len(a)==len(b)==len(c)==584
for x,y,z in zip(a,b,c,strict=True):
    assert all(x[k]==z[k] for k in ('set','frame','raw','control','tag','newtag','wrongReader','malformed'))
    assert all(x[k]==y[k] for k in ('set','frame','raw','packed'))
    assert y['tag']==x['newtag'] and y['identical']==1
    assert z['packed']>0
for s in range(1,5):
    p=[i for i,r in enumerate(a) if r['set']==s]
    print('class',s,*[sum(r[i][k] for i in p) for r,k in ((a,'control'),(a,'packed'),(c,'packed'))])
print('mode 5 bytes',sum(r['packed'] for r in c))
for r in (b,c):
    print('probes',sum(y.get('probes',y.get('malformed',0)) for y in r))
panel=read(root/'hold1960.csv')
hashes={r['sha256'].lower() for r in panel}
seen={r['sha256'].lower() for p in root.glob('hold*.csv') if int(p.stem[4:])<1960 for r in read(p) if r.get('sha256')}
assert len(hashes)==len(panel)>0 and not hashes&seen
it=iter(rows(1960))
order=((0,1,5,4),(1,4,0,5),(4,5,1,0),(5,0,4,1))
ids=(0,1,4,5)
files=[]
for i,f in enumerate(panel):
    n=int(f['bytes'])
    assert 0<n<=2**21
    runs={m:[] for m in ids}
    for t in range(-1,8):
        for m in order[(i+(0 if t<0 else t if t<4 else 7-t))%4]:
            r=next(it)
            assert (r['file'],r['raw'],r['trial'],r['mode'])==(i,n,t,m)
            assert min(r[k] for k in ('packed','enc','dec','ec','dc'))>0
            runs[m].append(r)
    for m,v in runs.items():
        assert len({(r['packed'],r['changed']) for r in v})==1
        assert v[0]['changed'] in (0,1)
        if not m:assert not v[0]['changed']
        if not v[0]['changed']:assert v[0]['packed']==runs[0][0]['packed']
    files.append((f['kind'],runs))
assert next(it,None) is None
for kind in ['all']+sorted({k for k,_ in files}):
    group=[r for k,r in files if kind=='all' or k==kind]
    print(kind,len(group),sum(r[0][0]['raw'] for r in group))
    def total(m,k):return sum(median(x[k] for x in r[m][1:]) for r in group)/1e6
    for m in ids:
        print(m,sum(r[m][0]['packed'] for r in group),sum(r[m][0]['changed'] for r in group),
              *[round(total(m,k),4) for k in ('enc','dec','ec','dc')],
              *[round(100*(total(m,k)/total(0,k)-1),3) for k in ('enc','dec')])
edge,=rows(1961)
assert edge['sections']==8731 and edge['aliased']==10*edge['sections']
assert edge['valid']==2116 and edge['truncated']==6*edge['valid']
assert edge['overlap']>0 and edge['damaged']==7*edge['valid']+edge['overlap']
print('mode 5 edges',edge)
guard=rows(1962)
assert len(guard)==714
for f,g in zip(guard,rows(1954),strict=True):
    assert all(f[k]==g[k] for k in ('shape','bytes','capacity'))
    assert 0<=f['written']<=f['capacity']
    if f['capacity']==4718592:assert f['written']>0
print('refusals',sum(r['written']==0 for r in guard))
for r,(w,m) in zip(rows(1963),[(w,m) for w in (1,20) for m in (4,5)],strict=True):
    assert (r['workers'],r['id'],r['frames'])==(w,19570+m,146)
    assert r['packed']==sum(x['packed'] for x in (a if m==4 else c) if x['set']==2)
    assert r['peak']>=r['prePeak'] and r['maxCharge']>=r['preCharge']
    print('memory MiB',w,m,round(r['peak']/2**20,3),round(r['maxCharge']/2**20,3))
