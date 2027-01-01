from pathlib import Path
from statistics import median
from collections import defaultdict,Counter
import sys,csv
p=Path(sys.argv[1])
exp=int(p.stem)
def rows(name):
    with (p.parent/f'{name}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k in ('layout','op') else float(v) if '.' in v else int(v) for k,v in r.items()}
prior={(r['set'],r['frame'],r['mode']):r for r in rows(1489) if r['trial']==-1 and r['layout']=='single' and r['op']=='e'}
assert len(prior)==1752
if exp in (1493,1494):
    by=defaultdict(list)
    for r in rows(exp):
        l,i,m=r['layout'],r['frame'],r['mode']
        assert r['codec']==920+m and r['op']=='d'
        b=prior[2,i,2]
        assert all(r[k]==b[k] for k in ('raw','tag'))
        if exp==1493:assert r['packed']==b['packed']
        if l=='single':assert r['worker']==r['cpu']==r['end_cpu']==0
        assert 0<=r['worker']<20 and r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        by[l,r['trial'],m].append(r)
    cfg={'single':4,'parallel':6}
    assert list(by)==[(l,t,(m+3*max(t,0))%8) for l,count in cfg.items() for t in range(-1,count) for m in range(8)]
    for v in by.values():
        assert [r['frame'] for r in v]==list(range(146)) and len({r['wall'] for r in v})==1
        assert [r['packed'] for r in v]==[r['packed'] for r in by['single',0,0]]
    print('restores',sum(map(len,by.values())),'packed',sum(r['packed'] for r in by['single',0,0]))
    for l,count in cfg.items():
        times=[[by[l,t,m][0]['wall'] for t in range(count)] for m in range(8)]
        for m,v in enumerate(times):
            print(l,m,round(median(v),3),end=' ')
            for k in [0,m&~1]:
                delta=[x/y-1 for x,y in zip(v,times[k])]
                print(round(100*median(delta),2),sum(x<0 for x in delta),end=' ')
            print()
elif exp==1495:
    [r]=rows(exp)
    assert r['roundtrips']==8*r['shortWrites']==8*3640
    assert r['compressed']>0 and r['truncated']==9*r['compressed']
    assert r['invalid']==3640+14*r['compressed']
    print(r)
elif exp in (1496,1497):
    count=8 if exp==1496 else 13
    by=defaultdict(list)
    for r in rows(exp):
        s,i,m,t=r['set'],r['frame'],r['mode'],r['trial']
        assert r['base']==prior[s,i,2]['packed']
        assert r['stored']<=r['parts'] and r['sections']<=r['total']+3*r['parts']
        by[s,m,t].append(r)
    assert len(by)==2*count*3
    for s in (1,2):
        ref=by[s,0,0]
        print(s,'sections',sum(r['parts'] for r in ref),'literals',sum(r['total'] for r in ref))
        for m in range(count):
            for t in (-1,0,1):
                v=by[s,m,t]
                assert [r['frame'] for r in v]==list(range(146))
                for r,b,q in zip(v,ref,by[s,0 if m==1 else m-5 if m>=8 else m,0]):
                    assert b['base']==b['packed']
                    assert (r['total'],r['parts'])==(b['total'],b['parts'])
                    assert r['packed']-r['sections']==b['packed']-b['sections']
                    assert all(r[k]==q[k] for k in ('packed','stored','total','parts'))
            print(m,sum(r['packed'] for r in v),sum(r['packed']-r['base'] for r in v),
                  sum(r['stored'] for r in v),*[round(sum(r[k] for r in by[s,m,t])/1000,2) for k in ('encode','decode') for t in (0,1)])
elif exp in (1498,1501):
    data=list(rows(exp))
    assert [(r['log'],r['lanes']) for r in data]==[(10,4),(11,4),(12,4),(13,4),(11,8)]
    for r in data:
        assert r['roundtrips']==768 and r['compressed']>0
        assert r['invalid']==384+(11+2*r['lanes'])*r['compressed']
        assert r['quotients']>14*(1<<r['log'])
    print({k:sum(r[k] for r in data) for k in ('quotients','roundtrips','compressed','invalid')})
    if exp==1501:assert data==list(rows(1498))
elif exp in (1499,1500):
    data=list(rows(exp))
    assert [(r['set'],r['frame']) for r in data]==[(s,i) for s in range(1,5) for i in range(146)]
    replay={(r['set'],r['frame']):r for r in rows(1497) if r['trial']==0 and r['mode']==0}
    fields='outer zhead plain rle sparse records stock seq dict storedWire coded'.split()
    for r in data:
        key=r['set'],r['frame']
        b=prior[key+(2,)]
        assert r['packed']==b['packed']==sum(r[k] for k in fields) and r['raw']==b['raw']
        assert r['type'] in (139,175,218) and bool(r['parts'])==(r['type']==218)
        if key in replay:
            q=replay[key]
            assert r['parts']==q['parts'] and r['stored']==q['stored']
            assert r['coded']+r['storedWire']==q['sections']
            assert r['opened']+r['storedWire']-3*r['stored']==q['total']
        else:assert not r['parts']
    if exp==1500:
        for r,q in zip(data,rows(1499)):
            assert all(r[k]==v for k,v in q.items())
            assert r['stockPlain']+r['stockHead']+r['stockRle']<=r['stock']
            if r['type']==139:assert r['sparseCopy']+r['sparse']==r['raw']
    for s in (1,2,3,4,0):
        v=[r for r in data if s==0 or r['set']==s]
        a={k:sum(r[k] for r in v) for k in list(v[0])[2:] if k!='type'}
        print(s,Counter(r['type'] for r in v),a)
        if exp==1500:
            direct=a['sparse']+a['plain']+a['storedWire']-3*a['stored']+a['stockPlain']
            own=a['coded']+a['dict']+a['records']
            stock=a['rle']+a['seq']+a['stock']-a['stockPlain']-a['stockHead']
            framing=a['outer']+a['zhead']+3*a['stored']+a['stockHead']
            assert own+stock+direct+framing==a['packed']
            print('direct,private,standard,framing',direct,own,stock,framing,
                  'pct all',round(100*own/a['packed'],4),
                  'pct coded',round(100*own/(own+stock),4) if own+stock else '-')
        else:print('wide sections pct',round(100*a['coded']/a['packed'],4))
else:raise ValueError(exp)
