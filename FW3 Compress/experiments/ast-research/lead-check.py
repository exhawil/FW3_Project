import csv,sys
from pathlib import Path
from collections import Counter
root=Path(sys.argv[1]).parent
def read(n):
    with (root/f'{n}.csv').open(encoding='utf-8-sig') as f:
        for row in csv.DictReader(f):
            yield {k:int(v) for k,v in row.items()}
ref={(x['frame'],x['codec']):x for x in read(1430)}
by={}
assert Path(sys.argv[1]).stem=='1438'
for x in read(1438):
    i,m=x['frame'],x['mode']
    a,b=ref[i,757],ref[i,1417]
    assert x['raw']==a['raw'] and x['tag']==a['tag']
    assert x['base']==a['packed'] and x['teacher']==b['packed']
    assert min(x.values())>=0 and x['packed']>x['seqBytes']+x['litBytes']
    assert x['miss']==b['gain']==x['first']+x['follow']+x['shortOnly']
    assert x['recovered']==x['lead']+x['tail']+x['other']
    assert x['lead']<=x['first'] and x['tail']<=x['follow'] and x['other']<=x['shortOnly']
    assert x['absent']<=x['offers']<=x['hints'] and x['redirects']<=x['hints']
    assert x['reads']<=x['stores'] and x['multi']<=x['groups']
    assert x['lost']<=a['copied'] and x['newCopy']+x['miss']+a['copied']<=x['raw']
    if m not in (4,8):assert x['offers']==0
    if not m:
        assert all(x[k]==a[v] for k,v in [('packed','packed'),('reads','reads757'),('stores','slots757'),('litBytes','litBytes'),('seqBytes','seqBytes')])
        assert not (x['lost'] or x['newCopy'] or x['recovered'] or x['hints'])
    else:
        assert all(x[k]==by[i,0][k] for k in ('groups','multi','first','follow','shortOnly'))
    assert (i,m) not in by
    by[i,m]=x
assert list(by)==[(i,m) for i in range(146) for m in range(10 if ref[i,757]['tag']==175 else 1)]
assert sum(by[i,0]['raw'] for i in range(146))==610000000
print('frame runs',len(by))
print('mode saved wins losses groups multi miss first follow shortOnly hints redirects offers absent recovered lead tail other newCopy lost reads stores')
for m in range(10):
    rows=[by[i,m] for i in range(146) if ref[i,757]['tag']==175]
    assert len(rows)==22
    t=Counter()
    for r in rows:t.update(r)
    print(m,t['base']-t['packed'],sum(r['base']>r['packed'] for r in rows),sum(r['base']<r['packed'] for r in rows),*(t[k] for k in list(rows[0])[7:-2]))
