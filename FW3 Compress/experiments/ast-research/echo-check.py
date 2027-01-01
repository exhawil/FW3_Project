from pathlib import Path
import sys,csv
path=Path(sys.argv[1])
exp=int(path.stem)
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(x) for k,x in r.items()} for r in csv.DictReader(f)]
data=rows(exp)
ctrl=rows(1543)
source=rows(1552)[::17]
assert len(ctrl)==len(source)==584
def key(a):return (a['set'],a['frame'])
if exp==1570:
    for a,r in zip(data,source,strict=True):
        assert key(a)==key(r) and a['count']==r['count']==a['rep']+a['explicit']
        assert a['seen']==sum(a[k] for k in 'age8 age32 age128 age512 age2048 other'.split())
        assert a['seenbits']<=a['bits'] and a['nearAny']<=a['significant']<=a['explicit']
    for s in range(1,5):
        print(s,{k:sum(r[k] for r in data if r['set']==s) for k in list(data[0])[2:]})
elif exp in (1571,1572):
    ids=[0,105,203,204,205,206,305,405,406,1406,1407,505,507,509,607,707,709,805,905,1005,1105,1205,1305]
    if exp==1572:ids=[0,205,405,1406,1503,1504,1505,1603,1604,1605,1606,1703,1704,1705,1706,1804,1805,1905,1906,2005,2006]
    assert len(data)==584*len(ids)
    for j,b in enumerate(source):
        block=data[j*len(ids):(j+1)*len(ids)]
        assert [x["mode"] for x in block]==ids
        assert block[0]['bytes']==b['bytes'] and not block[0]['hits']
        assert all(key(x)==key(b) and x['hits']<=b['count'] for x in block)
    for s in (1,2,3):
        print(s,'mode bytesDelta hits grossB encMs readMs resolveMs')
        for mode in ids:
            v=[x for x in data if x['mode']==mode and x['set']==s]
            def total(k):return sum(a[k] for a in v)
            if not mode:base=total('bytes')
            print(mode,total('bytes')-base,total('hits'),total('gross')//8,*[round(total(k)/1e6,2) for k in ('enc','dec','resolve')])
elif exp in (1573,1581):
    tags=(228,229) if exp==1573 else (230,231)
    if exp==1581:
        from collections import Counter
        deltas=Counter()
        for x in rows(1580):
            if 128<=x['count']<=21844 and x['g128']>=32:
                deltas[key(x)]+=x['trial']-x['old']
    trial=[x for x in rows(1572) if x['mode']==1605]
    ledger=rows(1533)
    for x,r,z,y,old in zip(data,ctrl,source,trial,ledger,strict=True):
        assert key(x)==key(r)==key(z)==key(y)==key(old)
        assert old['packed']==r['trial'] and old['type']==r['newtag']
        selected=r['newtag'] in (224,225)
        assert x['identical']==1 and x['newtag']==r['newtag']+(tags[0]-224)*selected
        assert all(x[k]==r[k] for k in ('base','tag','parts','commands'))
        change=y['bytes']-z['bytes'] if exp==1573 else deltas[key(x)]
        assert x['trial']==x['expected']==r['trial']+selected*change
        if selected:assert old['seq']==z['bytes']
    for s in (1,2,3,4,0):
        def total(v,k):return sum(a[k] for a in v if not s or a['set']==s)
        a=total(ctrl,'trial');b=total(data,'trial')
        print(s,a,b,b-a,'private frames',sum(x['newtag'] in tags for x in data if not s or x['set']==s))
    commands=private=stock=plain=header=0
    for x,r in zip(data,ledger,strict=True):
        part=(x['newtag'] in tags)*r['seq']
        commands+=part+x['trial']-r['packed']
        private+=r['coded']+r['dict']+r['records']
        stock+=r['rle']+r['seq']-part+r['stock']-r['stockPlain']-r['stockHead']
        plain+=r['sparse']+r['plain']+r['storedWire']-3*r['stored']+r['stockPlain']
        header+=r['outer']+r['zhead']+3*r['stored']+r['stockHead']
    private+=commands
    assert private+stock+plain+header==b
    print('commands, private, stock, plain, header',commands,private,stock,plain,header)
    print('coded share',100*private/(private+stock),'all output',100*private/b)
elif exp==1579:
    assert len(data)==6
    for i,r in enumerate(data):
        assert i==r['case'] and r['distances']==4194304 and r['recent']==3
        assert sum(list(r.values())[2:])==4194304
    assert all(any(r[k] for r in data) for k in ('nearA','nearB','nearC'))
    print('exhaustive distances',sum(r['distances'] for r in data),'histories',len(data))
elif exp==1580:
    from collections import defaultdict
    blocks=defaultdict(list)
    for r in data:blocks[key(r)].append(r)
    assert len(data)==11875
    for r,t in zip(source,(x for x in rows(1572) if x['mode']==1605),strict=True):
        v=blocks[key(r)]
        assert [x['section'] for x in v]==list(range(len(v)))
        assert sum(x['count'] for x in v)==r['count']
        assert sum(x['old'] for x in v)==r['bytes']
        assert sum(x['trial'] for x in v)==t['bytes']
        assert sum(x['gross'] for x in v)==t['gross']
    for s in (1,2):
        v=[x for x in data if x['set']==s]
        total=sum(x['count'] for x in v)
        print(s,'oracle',sum(max(0,x['old']-x['trial']) for x in v),'losses',sum(x['old']<x['trial'] for x in v))
        for p in (32,64,128,256):
            for k in (8,16,32,48,64,96,128):
                keep=[x for x in v if p<=x['count']<=21844 and x['g'+str(p)]*64>=k*p]
                print(s,p,k,len(keep),round(100*sum(x['count'] for x in keep)/total,2),sum(x['old']-x['trial'] for x in keep))
else:raise ValueError(exp)
