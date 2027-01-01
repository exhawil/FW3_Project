from pathlib import Path
import sys,csv
from statistics import median
p=Path(sys.argv[1])
exp=int(p.stem)
def load(path):
    with path.open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
data=load(p)
ref=load(p.with_name('1528.csv'))
assert len(ref)==584
if exp in (1534,1535):
    assert len(data)==16*len(ref)
    for i,r in enumerate(ref):
        v=data[i*16:i*16+16]
        assert [a['mode'] for a in v]==list(range(16))
        for a in v:
            assert (a['set'],a['frame'],a['packed'],a['count'])==(r['set'],r['frame'],r['trial'],r['commands'])
            assert all(a[k]==v[0][k] for k in list(a)[:-2])
            assert a['ns']>=0 and (a['blocks'] or not a['ns'])
    if exp==1535:
        for a,b in zip(data,load(p.with_name('1534.csv')),strict=True):
            assert all(a[k]==b[k] for k in a if k!='ns')
    for s in range(1,5):
        v=[a for a in data if a['set']==s]
        print(s,{k:sum(a[k] for a in v[::16]) for k in list(v[0])[3:-2]})
        print('ms',[round(sum(a['ns'] for a in v[i::16])/1e6,3) for i in range(16)])
elif exp in (1536,1543):
    assert data==ref
    print('Reconstructed',len(data),sum(r['trial'] for r in data))
elif exp==1542:
    [a]=data
    assert a['mode']==22 and a['valid']==2*(2+17*66*8*6*6+3+4096)
    assert a['invalid']==1882622
    print(a)
else:raise ValueError(exp)
