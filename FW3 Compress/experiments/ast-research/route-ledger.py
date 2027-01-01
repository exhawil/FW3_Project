import csv, sys
from pathlib import Path
path=Path(sys.argv[1])
def rows(i):
    with path.with_name(f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
exp=int(path.stem)
assert exp in (1776,1777)
wire=rows(1776)
assert len(wire)==584
for a,b,c in zip(wire,rows(1765),rows(1732),strict=True):
    assert all(a[k]==b[k]==c[k] for k in ('set','frame','raw'))
    assert a['type']==b['tag']==c['newtag'] and a['packed']==b['packed']==c['trial']
    assert a['dict']==c['trailer']
    seq=a['seq'] if a['type'] in (238,239) else 0
    lit=a['coded']+a['dict']+a['records']
    standard=a['rle']+a['seq']-seq+a['stock']-a['stockPlain']-a['stockHead']
    direct=a['sparse']+a['plain']+a['storedWire']-3*a['stored']+a['stockPlain']
    head=a['outer']+a['zhead']+3*a['stored']+a['stockHead']
    assert min(seq,lit,standard,direct,head)>=0 and seq+lit+standard+direct+head==a['packed']
    a.update(command=seq,private=lit,other=standard,direct=direct,header=head)
if exp==1777:
    data=rows(1777)
    for a,b,c in zip(wire,data,rows(1725),strict=True):
        assert all(a[k]==b[k] for k in ('set','frame','raw','packed','direct'))
        assert all(b[k]==c[k] for k in ('set','frame','raw','copy','commands','sparse'))
        assert a['opened']==b['literal'] and a['sparseCopy']==b['sparse']
        assert sum(b[k] for k in ('direct','copy','literal','sparse','other'))==b['raw']
else:data=wire
keys=('command','private','header','direct','other','packed') if exp==1776 else ('copy','literal','sparse','direct','other','raw','commands')
print('set',*keys,'all% coded%')
for s in (1,2,3,4,0):
    section=[r for r in data if not s or r['set']==s]
    assert len(section)==(146 if s else 584)
    assert sum(r['raw'] for r in section)==(610000000 if s else 2440000000)
    v=[sum(r[k] for r in section) for k in keys]
    own=sum(v[:2 if exp==1776 else 3])
    print(s,*v,round(100*own/v[5],5),round(100*own/(own+v[4]),5) if own+v[4] else None)
