from pathlib import Path
import csv,sys
path=Path(sys.argv[1])
exp=int(path.stem)
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(x) for k,x in r.items()} for r in csv.DictReader(f)]
ctrl=rows(1635)
data=rows(exp)
assert len(ctrl)==584
if exp==1643:
    for a,b in zip(ctrl,data,strict=True):
        assert (b['set'],b['frame'],b['packed'])==(a['set'],a['frame'],a['trial'])
        assert b['found']==b['sent']==b['coded']+b['rcmd']+b['scmd']
        assert b['issued']==b['text']+b['base']+b['wide']+b['other']==b['kept']+b['rle']+b['store']
        assert not (b['text'] or b['other'] or b['legacy'] or b['converted'])
        assert b['coded']==a['commands'] and b['kept']==(a['parts'] if a['newtag'] in (224,225) else 0)
    for s in range(1,5):
        print(s,{k:sum(r[k] for r in data if r['set']==s) for k in list(data[0])[4:]})
elif exp in (1654,1657):
    for a,b in zip(rows(1643),data,strict=True):
        assert all(b[k]==v for k,v in a.items() if k!='long')
        assert b['large']+b['tiny']==b['issued']
        assert b['stock']==(b['sent'] if exp==1654 and b['set']==1 and b['wide'] else 0)
        if exp==1657:
            assert b['avoided']==b['large'] and b['avoidedBytes']==b['largeBytes']
    if exp==1657:
        print('in-place sections / bytes',sum(b['avoided'] for b in data),sum(b['avoidedBytes'] for b in data))
    for s in range(1,5):
        print(s,{k:sum(r[k] for r in data if r['set']==s) for k in ('found','stock','large','largeBytes','tiny','tinyBytes')})
elif exp in (1644,1645,1655,1656):
    assert data==ctrl
    print('exact regenerated packets',len(data),sum(r['trial'] for r in data))
elif exp in (1652,1653):
    [a]=data
    assert a['mode']==exp-1651
    assert a['long']==len(range(65536,131070,31))*2
    assert a['tests']==2050+a['long'] and a['writes']==3*a['tests']
    assert a['commands']>1000000 and a['spills']==512
    if exp==1653:
        [b]=rows(1652)
        assert a==dict(b,mode=2)
    print(a)
elif exp==1664:
    sizes=[2047,2048,2049,4096,8192,65535,65536,65537,131071,131072,131073,262143,262144,262145,1048576,4194303,4194304]
    assert [(r['shape'],r['bytes'],r['capacity']) for r in data]==[(k,n,c) for k in range(6) for n in sizes
        for c in [n-32,n,n+32,n+48,n+64,n+96,4718592]]
    assert all(0<=r['written']<=r['capacity'] for r in data)
    print('frames',len(data),'private',sum(r['tag'] in (224,225) for r in data),
          'no space',sum(r['written']==0 for r in data))
else:raise ValueError(exp)
