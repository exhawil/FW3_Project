from pathlib import Path
import sys,csv
root=Path(sys.argv[1])
def rows(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
base=rows(1864)[:292]
pol={}
for r in rows(1833):
    if r['probes']:
        assert pol.setdefault((r['set'],r['frame']),r['policy'])==r['policy']
data=rows(1908)
assert len(data)==292*48
it=iter(data)
for a in base:
    totals=[0]*4
    for j in range(48):
        r=next(it)
        assert all(r[k]==a[k] for k in ('set','frame','raw','packed'))
        assert (r['policy'],r['band'],r['width'])==(j//16,(j//4)%4,8<<(j%4))
        if r['calls']:assert r['policy']==pol[a['set'],a['frame']]
        assert 0<=r['full']<=r['compared']<=r['calls']
        for name in ('Src','Dst'):
            assert 0<=r['extra'+name]<=r['cross'+name]<=r['compared']
            assert r['extra'+name]<=r['compared']-r['full']
        assert 0<=r['extraBytes']<=(r['compared']-r['full'])*(r['width']-1)
        totals[j%4]+=r['calls']
    assert len(set(totals))==1 and totals[0]>=a['commands']
print('policy band width calls probed continue% srcCross% excessSrc% excessDst% excessBytes/pairSide')
for p in (0,1,2):
    for band in (-1,0,1,2,3):
        for width in (8,16,32,64):
            sub=[r for r in data if r['policy']==p and (band<0 or r['band']==band) and r['width']==width]
            def total(k):return sum(r[k] for r in sub)
            n=total('compared')
            if not n:continue
            print(p,band,width,total('calls'),n,*[round(total(k)*100/n,3) for k in ('full','crossSrc','extraSrc','extraDst')],round(total('extraBytes')/n,3))
