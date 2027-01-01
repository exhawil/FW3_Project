from pathlib import Path
from statistics import median
import sys,csv
path=Path(sys.argv[1])
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:(float(v) if k in ('train','encode','decode') else int(v)) for k,v in r.items()} for r in csv.DictReader(f)]
run=int(path.stem)
data=rows(run)
if run==1757:
    assert data==[dict(overlap=19683,streams=512,rejected=2048,malformed=224,trees=51360,inplace=2048)]
    print(data)
    sys.exit()
if run==1748:
    assert data==[dict(overlap=19683,streams=512,rejected=1536,malformed=224,trees=51360)]
    print(data)
    sys.exit()
if run in (1759,1767,1783,1805,1819,1837):
    if run!=1759:assert data==rows(1759)
    assert len(data)==714
    for a,b in zip(rows(1723),data,strict=True):
        assert all(a[k]==b[k] for k in ('shape','bytes','capacity'))
        assert 0<=b['written']<=b['capacity']
        if b['capacity']==4718592:assert b['written']>0
    print(len(data),sum(r['tag'] in (238,239) for r in data),sum(r['written']==0 for r in data))
    sys.exit()
if run in (1750,1760,1769,1784,1806,1820,1838):
    engines={1750:(1709,1732,1746),1760:(1709,1746,1758),1769:(1758,1765,1766),1784:(1765,1781,1782),1806:(1765,1803,1804),1820:(1765,1817,1818),1838:(1818,1835,1836)}[run]
    for a,(w,i) in zip(data,[(w,i) for w in (1,20) for i in engines],strict=True):
        assert (a['id'],a['workers'],a['frames'])==(i,w,146)
        assert a['packed']==sum(b['base' if i==1709 else 'trial'] for b in rows(1732) if b['set']==2)
        print(i,w,round(a['peak']/2**20,3),round(a['maxCharge']/2**20,3))
    sys.exit()
if run in (1746,1758,1765,1766,1781,1782,1803,1804,1817,1818,1835,1836,1854,1855):
    for a,b in zip(rows(1732),data,strict=True):
        assert all(a[k]==b[k] for k in ('set','frame','raw'))
        assert a['trial']==b['packed'] and a['newtag']==b['tag'] and b['identical']==1
        assert b['probes']==max(0,a['probes']-2)
    print(run,len(data),sum(a['packed'] for a in data),sum(a['probes'] for a in data))
    sys.exit()
base=[r for r in rows(1732) if r['newtag']==238]
prior=[r for r in rows(1731) if r['mode']==2]
assert len(prior)==len(base)==286
kinds=sorted(set(r['mode'] for r in data))
passes=sorted(set(r['trial'] for r in data))
assert passes==[-1,0,1,2] and kinds==list(range({1741:1,1742:8,1743:6,1744:4,1745:4,1756:2}[run]))
assert len(data)==len(prior)*len(kinds)*len(passes)
for m in kinds:
    for t in passes:
        now=[r for r in data if r['mode']==m and r['trial']==t]
        for a,b,r in zip(base,prior,now,strict=True):
            assert (r['frame'],r['set'],r['packed'],r['dict'])==(a['frame'],a['set'],a['trial'],a['trailer'])
            assert (r['parts'],r['raw'],r['source'])==(b['parts'],b['raw'],b['wire'])
    fields=['train','encode','decode']
    if 'scan' in data[0]:fields+=list(data[0])[12:]
    if not m:print('mode set',*fields)
    for s in (1,2):
        v=[[r for r in data if r['trial']==t and r['set']==s and r['mode']==m] for t in passes[1:]]
        print(m,s,*[round(median(sum(a[k] for a in arm) for arm in v)/(1e3 if k in fields[:3] else 1e6),3) for k in fields])
