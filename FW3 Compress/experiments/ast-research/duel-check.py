from pathlib import Path
from collections import defaultdict
import csv,sys
path=Path(sys.argv[1])
exp=int(path.stem)
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:float(v) if '.' in v else int(v) for k,v in r.items()} for r in csv.DictReader(f)]
def files(i):
    with path.with_name('hold'+str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))
data=rows(exp)
if exp in (1705,1706):
    expect={}
    group={}
    if exp==1705:
        for a,b in zip(rows(1682),rows(1694),strict=True):
            if a['set']>2:continue
            k=a['set'],0,a['frame']
            expect[k]=a['trial'],b['trial']
            group[k]=str(a['set'])
    else:
        for s in (3,4,5):
            manifest=files([1524,1700,1607][s-3])
            cases=rows(1699+s-3)
            for a,b in zip([r for r in cases if r['mode']==0 and r['trial']==-1],[r for r in cases if r['mode']==1 and r['trial']==-1],strict=True):
                k=s,a['file'],a['frame']
                assert (b['file'],b['frame'])==k[1:]
                expect[k]=a['packed'],b['packed']
                group[k]=str(s)+Path(manifest[a['file']]['file']).suffix.lower()
    by=defaultdict(list)
    for a in data:by[a['set'],a['file'],a['frame']].append(a)
    assert set(by)==set(expect)
    samples=defaultdict(list)
    for k,allrows in by.items():
        assert all(expect[k]==(r['original'],r['revised']) for r in allrows)
        old,new=expect[k]
        assert sum(r['trial']-r['old'] for r in allrows)==new-old
        if allrows[-1]['part']==-2:
            r=allrows[-1]
            print('unpaired remainder',k,r['trial']-r['old'])
            allrows=allrows[:-1]
        assert [r['part'] for r in allrows]==list(range(-1,len(allrows)-1))
        for r in allrows[1:]:
            assert sum(r[q] for q in ['gHead','gAns','gExtra','mHead','mAns','mExtra','pad'])==8*(r['trial']-r['old'])
            samples[group[k]].append(r)
            if exp==1706:samples[str(k[0])].append(r)
    for g,v in sorted(samples.items()):
        d=[r['trial']-r['old'] for r in v]
        def tot(k):return sum(r[k] for r in v)/8
        def cost(k):return [round(tot(k+s)) for s in ('Head','Ans','Extra','Ideal','Model')]
        print(g,len(v),sum(d),sum(min(x,0) for x in d),sum(max(x,0) for x in d),sum(x>0 for x in d),cost('g'),cost('m'),round(tot('pad')))
elif exp==1707:
    tallies=defaultdict(lambda:defaultdict(int))
    keys=[(j,i) for j,n in enumerate([33,42,42,27,27,27,27]) for i in range(n)]
    for r in data:
        tallies[r['set'],r['half'],r['table'],r['symbol']][r['value']]+=r['hits']
    full=rows(1705)
    for s in (1,2):
        for h in (0,1):
            n=sum(1 for r in full if r['set']==s and r['frame']%2==h and r['count'])
            for j,i in keys:assert sum(tallies[s,h,j,i].values())==n
            for j in range(7):
                assert sum(v*t for a,i in keys if a==j for v,t in tallies[s,h,a,i].items())==256*n
    def cost(s,h,j,i,k):
        return sum(t*(2*(v+(1<<k)).bit_length()-k-1) for v,t in tallies[s,h,j,i].items())
    import math
    def entropy(s,h,j,i):
        d=tallies[s,h,j,i]
        n=sum(d.values());return sum(t*math.log2(n/t) for t in d.values())
    def pick(j,i):
        return min(range(8),key=lambda k:sum(cost(s,0,j,i,k) for s in [1,2]))
    by={k:pick(*k) for k in keys}
    import re
    bank=re.findall(r'"([0-7]+)"',(path.parent.parent/'duel-order.hpp').read_text(encoding='utf8'))
    assert len(bank)==7
    for j in range(7):
        order=''.join(str(by[a,i]) for a,i in keys if a==j)
        assert order==bank[j]
        print(j,order)
    for s in (1,2):
        for h in (0,1):
            base=sum(cost(s,h,j,i,0) for j,i in keys)
            trial=sum(cost(s,h,j,i,k) for (j,i),k in by.items())
            skip=sum(cost(s,h,j,i,k) for (j,i),k in by.items() if i)
            ideal=sum(entropy(s,h,j,i) for j,i in keys)
            print(s,h,'base,order,omit0,ideal',*[round(v/8) for v in (base,trial,skip,ideal)])
elif exp==1708:
    ctrl=rows(1693)[10::28]
    assert len(data)==16*len(ctrl)==16*584
    for j,a in enumerate(ctrl):
        v=data[j*16:(j+1)*16]
        assert [r['mode'] for r in v]==list(range(16))
        assert v[0]['bytes']==a['bytes'] and not v[0]['smaller']
        assert all((r['set'],r['frame'],r['parts'])==(a['set'],a['frame'],a['parts']) for r in v)
    for m in range(16):
        vals=data[m::16]
        changes=[sum(a['bytes']-b['bytes'] for a,b in zip(vals,ctrl,strict=True) if b['set']==s and b['frame']%2==h) for s in (1,2) for h in (0,1)]
        print(m,*changes,sum(changes),sum(r['smaller'] for r in vals if r['set']<=2),*[round(sum(r[k] for r in vals if r['set']<=2)/1e6,2) for k in ('enc','dec')])
elif exp in (1709,1710,1722):
    v=rows(1708)
    if exp!=1709:assert data==rows(1709)
    for j,(a,b) in enumerate(zip(rows(1694),data,strict=True)):
        expect=a.copy()
        if a['newtag'] in (234,235):
            expect['newtag']+=2
            delta=v[16*j+11]['bytes']-v[16*j]['bytes']
            expect['expected']+=delta
            expect['trial']+=delta
        assert expect==b and b['identical'],(a,b,expect)
    for s in (1,2,3,4):
        print(s,sum(a['trial'] for a in data if a['set']==s))
elif exp==1718:
    assert data==rows(1702)
    print(data)
elif exp in (1719,1723):
    old=rows(1703)
    if exp==1723:assert data==rows(1719)
    assert len(data)==len(old)==714
    for a,b in zip(old,data,strict=True):
        assert all(a[k]==b[k] for k in ('shape','bytes','capacity'))
        assert 0<=b['written']<=b['capacity']
        if b['capacity']==4718592:assert b['written']>0
    print('frames',len(data),'private',sum(r['tag'] in (236,237) for r in data),'no space',sum(r['written']==0 for r in data))
elif exp==1721:
    count=3*257*258//2
    assert data==[dict(valid=count,invalid=count+3*256,slots=count*256)]
    print(data)
else:raise ValueError(exp)
