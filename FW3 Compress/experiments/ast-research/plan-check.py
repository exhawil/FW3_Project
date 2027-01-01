from pathlib import Path
from statistics import median
import csv,sys
root=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
def rows(i):
    return [{k:int(v) for k,v in r.items()} for r in read(root/f'{i}.csv')]
assert rows(1969)==[dict(methods=6,exhaustive=177156,large=260,capacity=2048)]
a=rows(1970)
assert a==rows(1959) and len(a)==584
assert [sum(x[k] for x in a) for k in ('raw','packed','wrongReader','malformed')]==[2440000000,1485476284,584,1448]
assert rows(1972)==rows(1961) and rows(1974)==rows(1962)
assert len(rows(1974))==714
print('checked',len(a),'frames',rows(1972)[0])
panel=read(root/'hold1960.csv')
hashes={r['sha256'].lower() for r in panel}
seen={r['sha256'].lower() for p in root.glob('hold*.csv') if int(p.stem[4:])<1960 for r in read(p) if r.get('sha256')}
assert len(hashes)==len(panel)>0 and not hashes&seen
previous={r['file']:r['packed'] for r in rows(1960) if r['mode']==5 and r['trial']==0}
it=iter(rows(1973))
order=((11,5,7,6),(5,6,11,7),(6,7,5,11),(7,11,6,5))
ids=(11,5,6,7)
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
        if m in (5,11):assert not v[0]['changed'] and v[0]['packed']==previous[i]
        if not v[0]['changed']:assert v[0]['packed']==runs[11][0]['packed']
    files.append((f['kind'],runs))
assert next(it,None) is None
for kind in ['all']+sorted({k for k,_ in files}):
    group=[r for k,r in files if kind=='all' or k==kind]
    print(kind,len(group),sum(r[11][0]['raw'] for r in group))
    def total(m,k):return sum(median(x[k] for x in r[m][1:]) for r in group)/1e6
    for m in ids:
        print(m,sum(r[m][0]['packed'] for r in group),sum(r[m][0]['changed'] for r in group),
              *[round(total(m,k),4) for k in ('enc','dec','ec','dc')],
              *[round(100*(total(m,k)/total(11,k)-1),3) for k in ('enc','dec')])

for r,(w,i) in zip(rows(1975),[(w,i) for w in (1,20) for i in (19575,19705)],strict=True):
    assert (r['workers'],r['id'],r['frames'])==(w,i,146)
    assert r['packed']==sum(x['packed'] for x in a if x['set']==2)
    assert r['peak']>=r['prePeak'] and r['maxCharge']>=r['preCharge']
    print('memory MiB',w,i,round(r['peak']/2**20,3),round(r['maxCharge']/2**20,3))
