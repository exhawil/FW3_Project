import sys,csv
from pathlib import Path
from collections import Counter
root=Path(sys.argv[1]).parent
def rows(id):
    with (root/f'{id}.csv').open(encoding='utf-8-sig') as f:
        yield from csv.DictReader(f)
expected={(int(r['frame']),int(r['codec'])):int(r['packed']) for id in (1417,1427)
          for r in rows(id) if r['layout']=='hard1' and r['trial']=='-1' and r['op']=='e'}
by={}
for row in rows(1430):
    x={k:int(v) for k,v in row.items()}
    key=x['frame'],x['codec']
    assert key not in by and x['packed']==expected[key] and min(x.values())>=0
    assert sum(x[k] for k in 'd64 d4k d64k d256k d1m far'.split())==x['gain']
    assert sum(x[k] for k in 'g64 g512 g4096 long'.split())==x['gain']
    assert sum(x[k] for k in 'short notProbed noSource width displaced present'.split())==(x['gain'] if key[1]==1417 else 0)
    assert x['copied']+x['literals']<=x['raw'] and x['litBytes']+x['seqBytes']<x['packed']
    if x['tag']==139:assert not any(x[k] for k in list(x)[5:])
    else:assert x['tag']==175 and x['blocks'] and x['reads757']<=x['slots757']
    by[key]=x
assert list(by)==[(i,m) for i in range(146) for m in (659,757,1417)]
for i in range(146):
    a,b=by[i,757],by[i,1417]
    assert a['copied']-a['gain']==b['copied']-b['gain']
    assert a['tag']==b['tag']==by[i,659]['tag']
    if a['tag']==139:assert a['packed']==b['packed']==by[i,659]['packed']
for m in (659,757,1417):
    assert sum(by[i,m]['raw'] for i in range(146))==610000000
    s=Counter()
    for i in range(146):
        x=by[i,m]
        if x['tag']==175:s.update(x)
    print(m,sum(by[i,m]['packed'] for i in range(146)),dict(s))
    print('other raw bytes',s['raw']-s['copied']-s['literals'],'other wire bytes',s['packed']-s['litBytes']-s['seqBytes'])
screen={(int(r['frame']),int(r['mode'])):int(r['packed']) for r in rows(1421) if r['trial']=='0'}
for m in (71,69,67,65,25):
    print(m,sum(by[i,757]['packed']-screen[i,m] for i in range(146)))
