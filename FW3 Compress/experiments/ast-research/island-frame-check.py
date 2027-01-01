from pathlib import Path
from statistics import median
import csv,sys
root=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
def rows(i):
    return [{k:int(v) for k,v in r.items()} for r in read(root/f'{i}.csv')]
frames=rows(1981)
ctrl=rows(1970)
assert len(frames)==2*len(ctrl)==1168
replay={(r['frame'],r['mode']):r for r in rows(1979) if r['trial']==0}
for j,f in enumerate(ctrl):
    for k,m in enumerate((13,18)):
        r=frames[2*j+k]
        assert (r['set'],r['frame'],r['raw'],r['mode'],r['base'])==(f['set'],f['frame'],f['raw'],m,f['packed'])
        if f['set']==3 and f['newtag']==139:
            trial=replay[r['frame'],k+2]
            assert r['tag']==244 and r['records']==trial['count'] and r['packed']==trial['packed'] and r['rejections']==7
        else:
            assert r['packed']==r['base'] and r['tag']==f['newtag'] and not r['rejections']
for m in (13,18):
    group=[r for r in frames if r['mode']==m]
    hard=[r for r in group if r['set']==3]
    print(m,sum(r['packed'] for r in group),sum(r['rejections'] for r in group),sum(r['packed'] for r in hard),
          'smaller larger',sum(r['packed']<r['base'] for r in hard),sum(r['packed']>r['base'] for r in hard))
for r,(w,m) in zip(rows(1984),[(w,m) for w in (1,20) for m in (0,13,18)],strict=True):
    assert (r['workers'],r['id'],r['frames'])==(w,198100+m,146)
    assert r['packed']==sum(x['packed' if m else 'base'] for x in frames if x['mode']==(m or 13) and x['set']==3)
    assert r['peak']>=r['prePeak'] and r['maxCharge']>=r['preCharge']
    print('memory MiB',w,m,round(r['peak']/2**20,3),round(r['maxCharge']/2**20,3))
for run in (1980,1983):
    print('panel',run)
    panel=read(root/f'hold{run}.csv')
    hashes={r['sha256'].lower() for r in panel}
    seen={r['sha256'].lower() for p in root.glob('hold*.csv') if int(p.stem[4:])<run for r in read(p) if r.get('sha256')}
    assert len(hashes)==len(panel)>0 and not hashes&seen
    it=iter(rows(run))
    order=((0,1,18,13),(1,13,0,18),(13,18,1,0),(18,0,13,1))
    ids=(0,1,13,18)
    files=[]
    for i,f in enumerate(panel):
        n=int(f['bytes'])
        assert 0<n<=2**22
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
