from pathlib import Path
from statistics import median
import csv,sys
path=Path(sys.argv[1])
exp=int(path.stem)
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(x) for k,x in r.items()} for r in csv.DictReader(f)]
def key(r):return r['set'],r['frame']
control=rows(1596)
assert len(control)==584
data=rows(exp)
if exp==1609:
    assert len(data)==292*4
    for i,r in enumerate(control[:292]):
        v=data[4*i:4*i+4]
        assert [a['pass'] for a in v]==[-1,0,1,2]
        for a in v:
            assert key(r)==key(a) and r['trial']==a['packed']
            assert a['restored']==r['commands'] and a['reads']==r['parts']
            assert 0<a['read']+a['copy']<=a['dec']
    for s in [1,2]:
        v=[r for r in data if r['set']==s]
        def total(k):return sum(median(r[k] for r in v[j+1:j+4]) for j in range(0,len(v),4))
        print(s,{k:round(total(k)/1e6,3) for k in ['dec','read','load','pop','copy','enc']})
elif exp in (1610,1611,1612):
    methods=[999,32,33,34,35,36,37,38,39,40,41,42,43,0,16,48,17,18,19]
    if exp==1611:methods=[999,1000,1001,1002,1003,1004,1016,1017,1018,1019,1026,1048,1049,1050,1051,1052,1114,1178,1306,1434]
    if exp==1612:methods=[999,1003,1005,1035,1051,1053,1179,1181,1307,1515,1563,1565,1691,1819,2075,2203,3099,3227,3611,4123]
    size=len(methods)
    assert len(data)==size*len(control)
    for i,(q,x) in enumerate(zip(control,rows(1533),strict=True)):
        group=data[i*size:(i+1)*size]
        assert [r['mode'] for r in group]==methods
        for r in group:
            assert key(r)==key(q)==key(x) and r['packed']==q['trial']==x['packed']
            private=q['newtag'] in (224,225)
            assert r['blocks']==q['parts']*private and r['count']==q['commands']
            assert r['bytes']==x['seq']*private and r['bulk']<=r['count']
    for s in [1,2]:
        print(s,'mode read exec total bulk')
        for j,m in enumerate(methods):
            v=[r for r in data[j::size] if r['set']==s]
            a,b=[sum(r[k] for r in v)/1e6 for k in ('read','exec')]
            print(s,m,*[round(x,2) for x in (a,b,a+b)],sum(r['bulk'] for r in v))
elif exp==1613:
    assert data==[dict(mode=691,valid=654474,invalid=1882622)]
    print(data)
elif exp==1614:
    assert data==control
    print('matching control frames',len(data))
elif exp==1621:
    # Measure emitted bytes separately from the archive's retained input paths.
    assert data==rows(1533) and rows(1614)==control
    for i in (1383,1384):
        with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
            archive=list(csv.DictReader(f))
        def take(g,*routes):
            return sum(int(r['bytes']) for r in archive if int(r['group'])==g and int(r['route']) in routes)
        total=take(3,0,1,2,3,4)
        assert total==2440000000
        own=take(3,4)+take(0,0,3,4)
        print(i,'input',own,total,round(100*own/total,3),'excluding Store',round(100*own/(total-take(3,0)),3))
    search=[r for r in rows(1589) if r['mode']==1]
    assert len(search)==len(data)
    for s in (1,2,3,4,0):
        sums=[0]*9
        for a,b,c in zip(data,control,search,strict=True):
            if s and s!=a['set']:continue
            assert key(a)==key(b)==key(c) and b['identical']
            assert a['type']==b['newtag']==c['tag'] and a['packed']==b['trial']==c['bytes']
            cmd=a['seq'] if a['type'] in (224,225) else 0
            own=a['coded']+a['dict']+a['records']+cmd
            other=a['rle']+a['seq']-cmd+a['stock']-a['stockPlain']-a['stockHead']
            direct=a['sparse']+a['plain']+a['storedWire']-3*a['stored']+a['stockPlain']
            head=a['outer']+a['zhead']+3*a['stored']+a['stockHead']
            assert own+other+direct+head==a['packed'] and min(other,direct,head)>=0
            for j,v in enumerate((own,other,direct,head,cmd,a['packed'],b['base']-b['trial'],c['searched'],int(bool(cmd)))):
                sums[j]+=v
        own,other,direct,head,cmd,packed,delta,search_bytes,frames=sums
        print(s,sums,'own/coded',round(100*own/(own+other),3) if own+other else None,
              'own/output',round(100*own/packed,3))
else:raise ValueError(exp)
