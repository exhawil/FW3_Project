from pathlib import Path
import csv, sys
from statistics import median
from collections import Counter
root=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
def rows(i):
    return [{k:int(v) for k,v in r.items()} for r in read(root/f'{i}.csv')]
sizes=Counter()
for r in rows(1867):
    if r['mode']==10:sizes[r['set'],r['frame']]+=r['bytes']-r['control']
base,trial,keys=map(rows,(1860,1868,1870))
assert len(base)==len(trial)==len(keys)==584
for a,b,c in zip(base,trial,keys):
    assert all(a[k]==b[k]==c[k] for k in ('set','frame','raw'))
    assert b['control']==a['packed'] and a['tag']==b['tag']
    assert b['packed']==c['packed']==a['packed']+sizes[b['set'],b['frame']]
    assert c['identical'] and b['newtag']==c['tag']
    private=a['tag'] in (238,239)
    assert b['newtag']==a['tag']+16*private
    assert b['malformed']==(3+2*(a['tag']==238))*private
    assert b['wrongReader']==2*private and c['probes']==b['malformed']-private
for s in range(1,5):
    sub=[r for r in trial if r['set']==s]
    print(s,sum(r['control'] for r in sub),sum(r['packed'] for r in sub),
          sum(r['packed']<r['control'] for r in sub),sum(r['packed']>r['control'] for r in sub))
print('rejections',sum(r['malformed'] for r in trial),sum(r['wrongReader'] for r in trial),sum(r['probes'] for r in keys))
hold=read(root/'hold1872.csv')
seen={r.get('sha256','').lower() for p in root.glob('hold*.csv') if int(p.stem[4:])<1872 for r in read(p) if r.get('sha256')}
hashes={r['sha256'].lower() for r in hold}
assert len(hashes)==len(hold)==160 and not hashes&seen
data=rows(1872)
it=iter(data)
files=[]
for i,f in enumerate(hold):
    n=int(f['bytes'])
    assert 0<n<=4194304
    frames=[next(it) for j in range(14)]
    for j,r in enumerate(frames):
        t=j//2-1
        m=(i+t+1+(j%2))%2
        assert (r['file'],r['frame'],r['raw'],r['pass'],r['mode'])==(i,0,n,t,m)
        assert min(r[k] for k in ('enc','ec','dec','dc'))>0
        assert r['changed'] in (0,m)
    assert all(len({(r['packed'],r['changed']) for r in frames if r['mode']==m})==1 for m in (0,1))
    files.append((f['kind'],[[r for r in frames[2:] if r['mode']==m] for m in (0,1)]))
assert next(it,None) is None
for kind in ['all']+sorted({k for k,_ in files}):
    sub=[f for k,f in files if kind=='all' or k==kind]
    diff=[f[1][0]['packed']-f[0][0]['packed'] for f in sub]
    print(kind,len(sub),sum(f[0][0]['raw'] for f in sub),sum(diff),sum(x<0 for x in diff),sum(x>0 for x in diff))
    for m in (0,1):
        print(m,sum(f[m][0]['packed'] for f in sub),*[round(sum(median(r[k] for r in f[m]) for f in sub)/1e6,3) for k in ('enc','dec','ec','dc')])
guard=rows(1873)
assert len(guard)==714
for a,b in zip(guard,rows(1837),strict=True):
    assert all(a[k]==b[k] for k in ('shape','bytes','capacity'))
    assert 0<=a['written']<=a['capacity']
    if a['capacity']==4718592:assert a['written']>0
print('guarded',len(guard),sum(r['written']==0 for r in guard),sum(r['tag'] in (254,255) for r in guard))
for r,(w,i) in zip(rows(1874),[(w,i) for w in (1,20) for i in (1860,1868,1870)],strict=True):
    assert (r['id'],r['workers'],r['frames'])==(i,w,146)
    assert r['packed']==sum(x['control' if i==1860 else 'packed'] for x in trial if x['set']==2)
    assert r['peak']>=r['prePeak'] and r['maxCharge']>=r['preCharge']
    print('memory',i,w,round(r['peak']/2**20,3),round(r['maxCharge']/2**20,3))
assert rows(1875)==[dict(sections=1813,triples=577752,symbols=45,rejected=7249)]
