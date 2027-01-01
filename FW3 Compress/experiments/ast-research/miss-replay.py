import sys,csv
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
def rows(name):
    with path.with_name(str(name)+'.csv').open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))
d=[{k:int(v) for k,v in r.items()} for r in rows(path.stem)]
it=iter(d)
choices={'1852':(0,1,7),'1858':(0,4,5)}[path.stem]
order=tuple(tuple(choices[x] for x in p) for p in ((0,1,2),(1,2,0),(2,0,1),(2,1,0),(1,0,2),(0,2,1)))
n=0
frames=[]
for idx,manifest in enumerate((1841,1524,1700,1607,1717,1740)):
    old={(int(r['file']),int(r['frame'])):r for r in rows(1841+idx) if r['mode']=='1' and r['trial']=='0'}
    for i,f in enumerate(rows('hold'+str(manifest))):
        for j,start in enumerate(range(0,int(f['bytes']),4194304)):
            ref=old.pop((i,j))
            a=[next(it) for k in range(21)]
            assert [(r['pass'],r['mode']) for r in a]==[(t,m) for t in range(-1,6) for m in order[(n+3+j+t+1)%6]]
            assert all((r['file'],r['frame'],r['raw'])==(n,j,int(ref['raw'])) and r['ns']>0 and r['cycles']>0 for r in a)
            sizes=[]
            for m in choices:
                g=[r for r in a if r['mode']==m]
                assert len({(r['packed'],r['changed']) for r in g})==1
                if not m:assert not g[0]['changed'] and g[0]['packed']==int(ref['packed'])
                sizes.append((g[0]['packed'],g[0]['changed'],median(r['ns'] for r in g[1:]),median(r['cycles'] for r in g[1:])))
            frames.append(sizes)
        n+=1
    assert not old
assert next(it,None) is None
print(n,len(frames),len(d))
for sub in (frames,[a for a in frames if a[1][1] or a[2][1]]):
    print('frames',len(sub))
    for m in range(3):
        deltas=[a[m][0]-a[0][0] for a in sub]
        print(choices[m],sum(a[m][0] for a in sub),sum(deltas),sum(x<0 for x in deltas),
              sum(x>0 for x in deltas),*[round(sum(a[m][k] for a in sub)/1e6,3) for k in (2,3)])
