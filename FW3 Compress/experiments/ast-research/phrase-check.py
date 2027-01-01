from pathlib import Path
import sys,csv
path=Path(sys.argv[1])
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:(float(v) if k in ('train','encode','decode') else int(v)) for k,v in r.items()} for r in csv.DictReader(f)]
base=[r for r in rows(1726) if r['type']==236]
data=rows(int(path.stem))
if path.stem=='1738':
    assert data==[dict(overlap=19683,streams=512,rejected=1536)]
    print(data)
    sys.exit()
if path.stem=='1739':
    for a,(w,i) in zip(data,[(w,i) for w in (1,20) for i in (1709,1732)],strict=True):
        assert (a['id'],a['workers'],a['frames'])==(i,w,146)
        assert a['packed']==sum(b['base' if i==1709 else 'trial'] for b in rows(1732) if b['set']==2)
        print(i,w,round(a['peak']/2**20,3),round(a['maxCharge']/2**20,3))
    sys.exit()
if path.stem=='1732':
    ref={(a['set'],a['frame']):a for a in rows(1727) if a['mode']==2}
    assert len(data)==584
    for a,b in zip(rows(1726),data,strict=True):
        assert (a['set'],a['frame'],a['packed'],a['type'],a['raw'])==tuple(b[k] for k in ('set','frame','base','tag','raw'))
        r=ref.get((a['set'],a['frame']))
        assert bool(r)==(a['type']==236)
        assert b['trial']==a['packed']+(r['wire']-r['source'] if r else 0)
        assert b['trailer']==(r['dict'] if r else 0)
        assert b['newtag']==a['type']+2*(a['type'] in (236,237))
        assert b['probes']==(6 if r else 4 if a['type']==237 else 0)
    for s in (1,2,3,4,0):
        v=[r for r in data if not s or r['set']==s]
        print(s,*[sum(r[k] for r in v) for k in ('raw','base','trial','probes')])
    sys.exit()
modes=sorted(set(r['mode'] for r in data))
assert modes==list(range({1727:5,1728:3,1729:5,1730:6,1731:4}[int(path.stem)]))
if path.stem!='1727':
    ref={(r['set'],r['frame']):(r['wire'],r['dict']) for r in rows(1727) if r['mode']==2}
    for r in data:
        if 1<=r['mode']<={'1728':2,'1729':1,'1730':2,'1731':3}[path.stem]:
            assert (r['wire'],r['dict'])==ref[r['set'],r['frame']]
assert len(data)==len(base)*len(modes)
for m in modes:
    group=[r for r in data if r['mode']==m]
    for a,b in zip(base,group,strict=True):
        assert all(a[k]==b[k] for k in ('set','frame','packed','parts'))
        assert a['coded']+a['dict']+a['storedWire']==b['source']
        assert a['opened']+a['storedWire']-3*a['stored']==b['raw']
        assert m or b['source']==b['wire']
        assert 128<=b['dict']<=200
    for s in (1,2):
        subset=[r for r in group if r['set']==s]
        sums=[sum(r[k] for r in subset) for k in ('parts','raw','source','wire','dict','train','encode','decode')]
        delta=[r['wire']-r['source'] for r in subset]
        print(m,s,len(subset),sum(delta),sum(x<0 for x in delta),sum(x>0 for x in delta),*sums[:5],*[round(x/1000,3) for x in sums[5:]])
