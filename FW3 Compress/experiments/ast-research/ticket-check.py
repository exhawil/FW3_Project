from pathlib import Path
import sys,csv
path=Path(sys.argv[1])
exp=int(path.stem)
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
data=rows(exp)
ctrl=rows(1670)
assert len(ctrl)==584
if exp==1680:
    modes=[65535,32768,0,1,2,3,4,5,6,7,8,12,16,20,21,22,23,28,48,52,53,80,84,116,144,148]
    n=len(modes)
    assert len(data)==n*len(ctrl)
    for j,a in enumerate(rows(1667)[::5]):
        v=data[j*n:(j+1)*n]
        assert [b['mode'] for b in v]==modes
        for b in v:
            assert all(a[k]==b[k] for k in ('set','frame','parts','count'))
            assert b['high']==v[0]['high'] and b['count']>=b['high']
            assert b['ns']>0 or b['count']==0
    for s in [1,2,3]:
        print(s,'upper',sum(r['high'] for r in data[::n] if r['set']==s))
        def elapsed(j):return sum(r['ns'] for r in data[j::n] if r['set']==s)
        print(sorted([(m,round(elapsed(j)/1e6,3)) for j,m in enumerate(modes)],key=lambda x:x[1]))
elif exp in (1681,1682):
    assert data==ctrl
    print('all frame lengths and independent reconstruction flags match',len(ctrl))
elif exp==1689:
    assert data==rows(1653)
    print(data)
elif exp==1690:
    old=rows(1664)
    assert len(old)==len(data)==714
    for a,b in zip(old,data,strict=True):
        assert all(a[k]==b[k] for k in ('shape','bytes','capacity'))
        assert 0<=b['written']<=b['capacity']
        if b['capacity']==4718592:assert b['written']>0
    print('frames',len(data),'private',sum(r['tag'] in (232,233) for r in data),'no space',sum(r['written']==0 for r in data))
elif exp in (1692,1704,1720,1724,1749,1762,1770,1778,1786,1808,1822,1831,1840,1848):
    from statistics import median
    order=[(0,1,2),(1,2,0),(2,0,1),(2,1,0),(1,0,2),(0,2,1)]
    pos=0
    if exp in (1720,1724):ctrl=rows(1694)
    alt=rows(1709) if exp in (1720,1724) else rows(1694) if exp==1704 else ctrl
    if exp in (1749,1762,1778):ctrl,alt=rows(1709),rows(1732)
    if exp in (1770,1786,1808,1822,1831,1840,1848):ctrl=alt=rows(1732)
    for a,c in zip(ctrl,alt,strict=True):
        if a['set']>2:continue
        for t in range(-1,6):
            for j,m in enumerate(order[(a['frame']+t+1)%6]):
                b=data[pos];pos+=1
                assert (a['set'],a['frame'],(c if m else a)['trial'],t,j,m)==tuple(b[k] for k in ('set','frame','packed','pass','pos','mode'))
                assert min(b[k] for k in ('enc','dec','ec','dc'))>0
    assert len(data)==pos==6132
    for s in (1,2):
        for key in ('enc','dec','ec','dc'):
            groups=[[sum(b[key] for b in data if b['set']==s and b['pass']==p and b['mode']==m)/1e6 for p in range(6)] for m in range(3)]
            print(s,key,'medians',*[round(median(a),3) for a in groups])
            for m in ((1,2,3) if exp in (1749,1762,1770,1778,1786,1808,1822,1831,1840,1848) else (1,2)):
                d=[100*(a/b-1) for a,b in zip(groups[min(m,2)],groups[int(m==3)])]
                print(m,round(median(d),2),sum(x<0 for x in d),[round(x,2) for x in d])
else:raise ValueError(exp)
