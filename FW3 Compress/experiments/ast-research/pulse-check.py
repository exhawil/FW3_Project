from pathlib import Path
import csv,sys
p=Path(sys.argv[1])
def load(path):
    with path.open(encoding='utf-8-sig') as f:
        return [dict((k,int(v)) for k,v in a.items()) for a in csv.DictReader(f)]
data=load(p)
exp=int(p.stem)
ref=load(p.with_name('1543.csv'))
if exp in (1549,1550,1551,1552,1622,1623,1632,1633,1634):
    with p.with_name('1517.csv').open(encoding='utf-8-sig') as f:
        ctrl=[a for a in csv.DictReader(f) if a['mode']=='5']
    assert len(ctrl)==len(ref)==584
    modes=16 if exp in (1632,1633,1634) else 17
    assert len(data)==len(ctrl)*modes
    for i,r in enumerate(ctrl):
        v=data[i*modes:(i+1)*modes]
        assert [a['mode'] for a in v]==list(range(modes))
        for a in v:
            assert all(a[k]==int(r[k]) for k in ('set','frame','count','bytes','parts'))
            assert a['ns']>=0 and (a['ns'] or not a['parts'])
    for s in range(1,5):
        v=[a for a in data if a['set']==s]
        print(s,sum(a['count'] for a in v[::modes]),sum(a['bytes'] for a in v[::modes]),
              [round(sum(a['ns'] for a in v[j::modes])/1e6,3) for j in range(modes)])
elif exp==1642:
    [a]=data
    assert a['cases']==262529 and a['triples']>1600000
    print(a)
elif exp in (1553,1625,1635):
    assert data==ref
    print('byte exact packets',len(ref),sum(r['trial'] for r in ref))
elif exp in (1559,1568,1624):
    [a]=data
    intervals=256*257//2
    assert a['tables']==3*intervals and a['orders']==4*intervals and a['bytes']==257*32
    assert 0<=a['shortRejected']<=a['tables']
    print(a)
elif exp==1560:
    assert len(data)==584*7
    for i,r in enumerate(ref):
        v=data[i*7:i*7+7]
        assert [a['mode'] for a in v]==list(range(7))
        assert len({a['sections'] for a in v})==1
        for a in v:
            assert (a['set'],a['frame'],a['repeats'])==(r['set'],r['frame'],8)
            assert 0<=a['sections']<=r['parts']
            assert (not a['sections'])==(not a['ns'])
    for s in range(1,5):
        v=[a for a in data if a['set']==s]
        print(s,sum(a['sections'] for a in v[::7]),
            [round(sum(a['ns'] for a in v[j::7])/8e6,3) for j in range(7)])
elif exp==1561:
    ctrl=load(p.with_name('1552.csv'))[::17]
    assert len(data)==584*8 and len(ctrl)==584
    for i,r in enumerate(ctrl):
        v=data[i*8:i*8+8]
        assert [a['mode'] for a in v]==list(range(8))
        assert v[0]['bytes']==r['bytes'] and not v[0]['smaller']
        for a in v:
            assert all(a[k]==r[k] for k in ('set','frame','parts'))
            assert a['smaller']<=r['parts'] and a['bits']<=a['bytes']*8
            assert abs(8*(a['bytes']-r['bytes'])-(a['bits']-v[0]['bits']))<=7*r['parts']
    for s in range(1,5):
        v=[a for a in data if a['set']==s]
        print(s,'bytes bits smaller enc(ms) dec(ms)')
        for j in range(8):
            print(j,*[sum(a[k] for a in v[j::8]) for k in ('bytes','bits','smaller')],
                  *[round(sum(a[k] for a in v[j::8])/1e6,3) for k in ('enc','dec')])
elif exp==1562:
    cost=load(p.with_name('1561.csv'))
    assert len(cost)==584*8
    for j,(a,b) in enumerate(zip(ref,data,strict=True)):
        assert all(a[k]==b[k] for k in ['set','frame','base','tag','parts','commands'])
        assert b['trial']==b['expected'] and b['identical']
        selected=a['newtag'] in (224,225)
        assert b['newtag']==a['newtag']+2*selected
        delta=cost[j*8+1]['bytes']-cost[j*8]['bytes']
        assert b['trial']==a['trial']+delta*selected
    for s in range(5):
        v=[(a,b) for a,b in zip(ref,data) if not s or a['set']==s]
        print(s,sum(b['trial'] for a,b in v),sum(b['trial']-a['trial'] for a,b in v),sum(b['trial']<a['trial'] for a,b in v))
elif exp==1569:
    active=[]
    for a,b in zip(data,load(p.with_name('1562.csv')),strict=True):
        assert (a['set'],a['frame'],a['packed'],a['tag'])==(b['set'],b['frame'],b['trial'],b['newtag'])
        if a['tag'] in (226,227):
            assert a['section']>=16 and a['range']==0 and a['drop'] in (0,1) and a['flip'] in (0,1)
            active.append(a)
        else:assert a['drop']==a['flip']==a['range']==-1 and a['section']==0
    assert len(active)==292
    print(len(active),{k:sum(a[k] for a in active) for k in ('drop','flip','range')})
else:raise ValueError(exp)
