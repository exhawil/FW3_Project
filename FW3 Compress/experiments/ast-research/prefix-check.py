from pathlib import Path
from collections import Counter,defaultdict
from statistics import median
import csv,sys
path=Path(sys.argv[1])
def rows(p):
    with p.open() as f:
        for r in csv.DictReader(f):
            yield {k:(v if k in ('set','group','layout','op','role') else float(v) if '.' in v else int(v)) for k,v in r.items()}
def audit():
    ref={(r['set'],r['frame']):r for r in rows(path.parent/'1209'/'walk-audit.csv') if r['probes']}
    cases=defaultdict(Counter)
    found=set()
    for r in rows(path):
        k=r.pop('set'),r.pop('frame')
        assert k not in found
        found.add(k)
        route=r.pop('route')
        if k in ref:
            x=ref[k]
            assert route==x['route'] and r['packed']==x['packed']
            assert r['probes']==x['probes']==r['w0']==r['w1']==r['miss']+r['rep']+r['direct']
            assert r['direct']==x['left']+x['right']==sum(r['u'+str(j)] for j in range(4))==r['retained']+r['lost']
            assert r['rep']==x['repeats'] and r['w2']==r['w3']
            assert r['newShort']<=r['miss']
            cases[k[0],route].update(r)
        else:assert not r['probes']
    assert len(found)==584 and not set(ref)-found
    for k,r in cases.items():
        print(k,'miss direct newShort newBack newFull newNear lost addedBytes lostBytes')
        print(*(r[key] for key in 'miss direct newShort newBack newFull newNear lost addedBytes lostBytes'.split()))
        for j in '0123':
            w,u,b=[r[key+j] for key in 'wub']
            print(j,w,u,b,round(100*u/w,2),round(b/u,2))
if path.stem=='1220':audit()
def screen(start):
    ref={(r['set'],r['frame']):r for r in rows(path.parent/'1210'/'walk-packed.csv')
         if r['mode']==0 and r['trial']==-1 and r['route'] in (74,243)}
    ms=[0,573,*range(start,start+12)]
    g=defaultdict(list)
    for r in rows(path):
        k=r['set'],r['frame']
        old=ref[k]
        assert (r['raw'],r['route'])==(old['raw'],old['route'])
        if r['mode'] in (0,573):assert r['packed']==old['packed']
        assert r['enc']>0 and r['dec']>0
        g[k].append(r)
    assert set(g)==set(ref)
    times={}
    for k,group in g.items():
        assert [(r['trial'],r['mode']) for r in group]==[(t,ms[(k[1]+j+3*(t+1))%14]) for t in range(-1,5) for j in range(14)]
        for m in ms:
            cases=[r for r in group if r['mode']==m]
            assert len(set(r['packed'] for r in cases))==1
            times[k,m]=(cases[0]['packed'],*(median(x[op] for x in cases[1:])/1000 for op in ('enc','dec')))
    print('verified',sum(map(len,g.values())))
    for group in ('regular','normalized','other','all'):
        keys=[k for k in ref if group=='all' or group==('other' if k[0]!='02-medium' else 'normalized' if ref[k]['route']==243 else 'regular')]
        print(group,len(keys),'mode bytes diff enc_ms dec_ms encWins decWins')
        for m in ms:
            b,e,d=map(sum,zip(*(times[k,m] for k in keys)))
            if not m:base=b
            print(m,b,b-base,round(e,3),round(d,3),*(sum(times[k,m][i]<times[k,0][i] for k in keys) for i in (1,2)))
if path.stem in ('1221','1222'):screen(630 if path.stem=='1221' else 642)
if path.stem=='1223':
    groups=defaultdict(list)
    for r in rows(path):groups[r['raw'],r['pattern']].append(r)
    assert set(groups)=={(n+shift,p) for n in (4096,65536,131072,262144,4194304)
        for shift in (-13,-12,-11,-8,-1,0,1,7,8,11,12,13) if n+shift<=4194304 for p in range(4)}
    for group in groups.values():
        assert [r['mode'] for r in group]==list(range(630,654))
        assert group[0]['packed']==group[12]['packed']
    print('verified edges',len(groups)*24,Counter(g[0]['route'] for g in groups.values()))
    data={(r['set'],r['frame'],r['mode']):r['packed'] for r in rows(path.parent/'1221.csv')}
    for r in rows(path.parent/'1222.csv'):
        if r['mode']==642:assert r['packed']==data[r['set'],r['frame'],630]
def full(held):
    batch=path.stem=='1226'
    baseline={(r['group'],r['frame']):r for r in rows(path.parent/'1212.csv') if r['trial']==-1}
    if batch:
        with (path.parent/'hold1226.csv').open() as f:files=list(csv.DictReader(f))
        assert len({x['sha256'] for x in files})==len(files)
        n=sum(int(x['bytes']) for x in files)
        print(len(files),'files',n,'bytes')
        config={name:(t,n) for name,t in zip(('auto20','cores14','fixed20','cpu0'),(10,8,8,4))}
        cpus=[r['cpu'] for r in rows(path.parent/'cpus1213.csv')]
    elif held:
        with (path.parent/'hold1225.csv').open() as f:files=list(csv.DictReader(f))
        config={'file'+str(i):(8,int(r['bytes'])) for i,r in enumerate(files)}
    else:config={k:(t,610000000) for k,t in zip(('01-easy','single','parallel','03-hard','04-random'),(0,4,10,0,0))}
    g=defaultdict(list)
    for r in rows(path):
        name=r['layout']
        assert r['codec']==(573,654)[r['mode']] and r['cycles']>0
        assert 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        if name in ('single','cpu0') or held:assert r['worker']==r['cpu']==r['end_cpu']==0
        if name in ('cores14','fixed20'):
            assert r['worker']<(14 if name=='cores14' else 20)
            assert r['cpu']==r['end_cpu']==cpus[r['worker']]
        k=name,r['trial'],r['mode'],r['op']
        g[k].append(r)
    assert list(g)==[(name,t,(j+t+1)%2,op) for name,(rounds,n) in config.items() for t in range(-1,rounds) for j in range(2) for op in 'ed']
    totals=[0,0]
    times=Counter()
    for name,(rounds,n) in config.items():
        sizes=[]
        for m in range(2):
            old=g[name,-1,m,'e']
            sizes.append(sum(x['packed'] for x in old))
            if name not in ('parallel','cores14','fixed20','cpu0'):totals[m]+=sizes[-1]
            assert sum(x['raw'] for x in old)==n and len(old)==(n+4194303)//4194304
            for i,x in enumerate(old):
                if batch:assert x['packed']==g['auto20',-1,m,'e'][i]['packed']
                elif not held and not m:
                    ref=baseline['02-medium' if name in ('single','parallel') else name,i]
                    assert x['packed']==ref['packed'] and x['raw']==ref['raw']
                if m and x['tag']!=243:assert x['packed']==g[name,-1,0,'e'][i]['packed']
                if name=='parallel':assert x['packed']==g['single',-1,m,'e'][i]['packed']
            for t in range(-1,rounds):
                for op in 'ed':
                    run=g[name,t,m,op]
                    assert len(run)==len(old) and len({x['wall'] for x in run})==1
                    assert all(x['frame']==i and (x['packed'],x['raw'],x['tag'])==(y['packed'],y['raw'],y['tag']) for i,(x,y) in enumerate(zip(run,old)))
        print(name,sum(x['tag']==243 for x in old),'normalized',*sizes,'diff',sizes[1]-sizes[0])
        if rounds:
            for op in 'ed':
                a,b=([g[name,t,m,op][0]['wall'] for t in range(rounds)] for m in range(2))
                times[op,0]+=median(a)
                times[op,1]+=median(b)
                print(op,*(round(median(v),3) for v in (a,b)),round(100*(median(b)/median(a)-1),2),sum(x<y for x,y in zip(b,a)),'/',rounds)
    print('bytes',*totals,'roundtrips',sum(map(len,g.values()))//2,'peak MiB',round(max(run[0]['peak'] for run in g.values())/2**20,2))
    if held:print('sum file medians',times)
if path.stem in ('1224','1225','1226'):full(path.stem=='1225')
if path.stem=='1227':
    data=list(rows(path))
    assert [x['raw'] for x in data]==[n+shift for n in (4096,65536,131072,262144,524288,1048576,2097152,4194304)
        for shift in (-13,-12,-11,-8,-1,0,1,7,8,11,12,13) if n+shift<=4194304]
    assert data[-1]['route']==243
    print('fixed edges',len(data),Counter(x['route'] for x in data))
if path.stem=='1228':
    ref={(r['mode'],r['frame']):r['packed'] for r in rows(path.parent/'1224.csv')
         if r['layout']=='single' and r['op']=='e' and r['trial']==-1}
    g=defaultdict(list)
    rounds={'parallel':10,'single':5}
    for r in rows(path):
        name=r['layout']
        assert r['codec']==(573 if r['mode']==0 else 653+r['mode'])
        if name=='single':assert r['worker']==r['cpu']==r['end_cpu']==0
        assert 0<=r['plan']<=r['start']<=r['stop']<=r['wall'] and r['cycles']>0
        g[name,r['trial'],r['mode'],r['op']].append(r)
    assert list(g)==[(name,t,(j+t+1 if t<5 else t-j)%5,op)
        for name,n in rounds.items() for t in range(-1,n) for j in range(5) for op in 'ed']
    for (name,t,m,op),group in g.items():
        assert len(group)==146 and len({r['wall'] for r in group})==1
        assert sum(r['raw'] for r in group)==610000000
        for i,r in enumerate(group):
            assert r['frame']==i and r['packed']==g['parallel',-1,m,'e'][i]['packed']
            if m in (0,1,3):assert r['packed']==ref[int(m==1),i]
    print('verified',len(g)*73,'peak MiB',round(max(v[0]['peak'] for v in g.values())/2**20,2))
    for name,n in rounds.items():
        for m in range(5):
            frames=g[name,-1,m,'e']
            print(name,frames[0]['codec'],sum(r['packed'] for r in frames),end=' ')
            for op in 'ed':
                times=[g[name,t,m,op][0]['wall'] for t in range(n)]
                print(op,round(median(times),3),sum(v<g[name,t,0,op][0]['wall'] for t,v in enumerate(times)),end=' ')
            print()
        for small,big in ((1,4),(2,3),(1,2),(4,3)):
            a,b=([g[name,t,m,'e'][0]['wall'] for t in range(n)] for m in (small,big))
            print('encode',small+653,'vs',big+653,round(100*(median(a)/median(b)-1),2),sum(x<y for x,y in zip(a,b)))
