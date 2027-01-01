import csv,sys,statistics as st
from pathlib import Path
path=Path(sys.argv[1])
exp=int(path.stem)
def load(p):
    with p.open(encoding='utf-8-sig') as f:
        return [{k:int(x) for k,x in r.items()} for r in csv.DictReader(f)]
ref=load(path.with_name('1521.csv'))
key=lambda r:(r['set'],r['frame'])
assert [key(r) for r in ref]==[(s,i) for s in range(1,5) for i in range(146)]
if exp in (1526,1527):
    data=load(path)
    assert len(data)==292*4
    for a,b in zip(data,[r for r in ref[:292] for i in range(4)]):
        assert key(a)==key(b) and a['packed']==b['trial'] and a['restored']==b['commands']
        assert a['commands']>=a['restored'] and a['reads']<=a['writes']
    for s in (1,2):
        v=[r for r in data if r['set']==s]
        assert [r['pass'] for r in v]==[-1,0,1,2]*146
        def total(k):return sum(st.median(r[k] for r in v[i+1:i+4]) for i in range(0,len(v),4))
        print(s,{k:total(k)/1e6 for k in list(v[0])[4:15]},{k:total(k) for k in list(v[0])[15:]})
if exp in (1526,1527,1533):
    fresh=load(path) if exp==1533 else None
    assert fresh is None or len(fresh)==len(ref)
    old=load(path.with_name('1500.csv'))
    rows=[]
    for a,b in zip(old,ref,strict=True):
        assert key(a)==key(b) and a['packed']==b['base'] and a['type']==b['tag'] and b['identical']
        cmd=b['newtag'] in (224,225)
        if fresh is not None:
            now=fresh[len(rows)]
            assert now['type']==b['newtag'] and now['packed']==b['trial']
            assert all(now[k]==a[k] for k in a if k not in ('seq','type','packed'))
            assert now['seq']==a['seq']+b['trial']-b['base']
        moved=a['seq'] if cmd else 0
        assert cmd or b['trial']==b['base']
        private=a['coded']+a['dict']+a['records']+moved+b['trial']-b['base']
        stock=a['rle']+a['seq']-moved+a['stock']-a['stockPlain']-a['stockHead']
        raw=a['sparse']+a['plain']+a['storedWire']-3*a['stored']+a['stockPlain']
        head=a['outer']+a['zhead']+3*a['stored']+a['stockHead']
        assert private+stock+raw+head==b['trial'] and min(private,stock,raw,head)>=0
        if fresh is not None:
            assert private==now['coded']+now['dict']+now['records']+cmd*now['seq']
        rows.append([private,stock,raw,head,b['trial'],moved+b['trial']-b['base']])
    for s in range(5):
        x=list(map(sum,zip(*(rows[146*(s-1):146*s] if s else rows))))
        print(s,x,100*x[0]/(x[0]+x[1]) if sum(x[:2]) else None,100*x[0]/x[4])
elif exp==1528:
    assert load(path)==ref
    print("Exact frame reconstructions",len(ref),"output",sum(r["trial"] for r in ref))
else:raise ValueError(exp)
