from pathlib import Path
import csv, sys
from statistics import median
root=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
def rows(i):
    return [{k:int(v) for k,v in r.items()} for r in read(root/f'{i}.csv')]
base=rows(1860)
group=sys.argv[2] if len(sys.argv)>2 else 'match'
frames,guards,panels={
    'match':((1890,1894,1900),(1896,1902),(1898,1899,1904,1905)),
    'mix':((1906,1911),(1913,),(1915,)),
    'restore':((1911,1920),(1922,),(1925,)),
    'isolate':((1911,1920,1928,1929),(1933,),(1936,)),
    'literal':((1929,1940),(1943,),(1945,)),
}[group]
assert len(base)==584 and all(base==rows(i) for i in frames)
print('identical',len(base),'malformed',sum(r['probes'] for r in base))
if group=='literal':
    edge,=rows(1942)
    assert edge['sides']==2*sum(r['sections'] for r in rows(1937) if r['pass']==0)
    assert edge['cuts']==edge['sides']*4 and edge['flips']==edge['sides']*6
    assert 0<edge['invalid']<edge['flips'] and edge['synthetic']==84*2*2*2
    print('literal edges',edge)
elif group in ('restore','isolate'):
    edge,=rows(1924 if group=='restore' else 1935)
    assert edge['sections']==768 and edge['flips']==6128 and edge['invalid']==3834
    assert edge['frames']==171 and edge['custom']>0 and edge['rejects']==3*edge['custom']
    print('edge',edge)
else:
    modes=8 if group=='mix' else 7
    assert rows(1909 if group=='mix' else 1893)==[dict(modes=modes,checks=(133*134//2*80*2+24)*modes)]
for test in guards:
    guard=rows(test)
    assert len(guard)==714
    for a,b in zip(guard,rows(1837),strict=True):
        assert all(a[k]==b[k] for k in ('shape','bytes','capacity'))
        assert 0<=a['written']<=a['capacity']
        if a['capacity']==4718592:assert a['written']>0
    print('guarded',len(guard),sum(r['written']==0 for r in guard),sum(r['tag'] in (238,239) for r in guard))
    engines={1896:(1860,1890,1894),1902:(1860,1900),1913:(1860,1911),1922:(1911,1920),
             1933:(1911,1920,1928,1929),1943:(1929,1940)}[test]
    for r,(w,i) in zip(rows(test+1),[(w,i) for w in (1,20) for i in engines],strict=True):
        assert (r['id'],r['workers'],r['frames'])==(i,w,146)
        assert r['packed']==sum(x['packed'] for x in base if x['set']==2)
        assert r['peak']>=r['prePeak'] and r['maxCharge']>=r['preCharge']
        print('memory',i,w,round(r['peak']/2**20,3),round(r['maxCharge']/2**20,3))
for run in panels:
    panel=run-run%2 if group=='match' else run
    hold=read(root/f'hold{panel}.csv')
    seen={r.get('sha256','').lower() for p in root.glob('hold*.csv') if int(p.stem[4:])<panel for r in read(p) if r.get('sha256')}
    hashes={r['sha256'].lower() for r in hold}
    assert len(hashes)==len(hold) and len(hold)>0 and not hashes&seen
    print(run)
    data=rows(run)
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
            assert r['changed'] ==0
        assert all(len({(r['packed'],r['changed']) for r in frames if r['mode']==m})==1 for m in (0,1))
        assert len({r["packed"] for r in frames})==1
        files.append((f['kind'],[[r for r in frames[2:] if r['mode']==m] for m in (0,1)]))
    assert next(it,None) is None
    for kind in ['all']+sorted({k for k,_ in files}):
        sub=[f for k,f in files if kind=='all' or k==kind]
        diff=[f[1][0]['packed']-f[0][0]['packed'] for f in sub]
        print(kind,len(sub),sum(f[0][0]['raw'] for f in sub),sum(diff),sum(x<0 for x in diff),sum(x>0 for x in diff))
        for m in (0,1):
            print(m,sum(f[m][0]['packed'] for f in sub),*[round(sum(median(r[k] for r in f[m]) for f in sub)/1e6,3) for k in ('enc','dec','ec','dc')])
