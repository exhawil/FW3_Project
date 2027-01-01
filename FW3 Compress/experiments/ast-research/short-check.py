from pathlib import Path
from collections import Counter,defaultdict
from statistics import median
import sys,csv
root=Path(sys.argv[1]).parent
run=int(Path(sys.argv[1]).stem)
def rows(n):
    with (root/f'{n}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k=='set' else float(v) if '.' in v else int(v) for k,v in r.items()}
if run==1372:
    lead={(r['set'],r['bits']):r for r in rows(1347)}
    seen=set();total=defaultdict(Counter)
    for r in rows(run):
        s,b,g=r.pop('set'),r.pop('bits'),r.pop('group')
        assert (s,b,g) not in seen
        seen.add((s,b,g))
        assert r.pop('archive')==lead[s,b]['archive']
        assert sum(r[v] for v in 'repeat wide invalid duplicate previous unique'.split())==r['probes']
        assert r['distinct']<=r['unique'] and r['hit']>=r['distinct']
        for j in (g%2,2):total[s,b,j].update(r)
    assert seen=={(s,b,g) for s,b in lead for g in range(4)}
    for (s,b,j),r in sorted(total.items()):
        if j==2:
            assert lead[s,b]['probes']==r['probes']
            assert lead[s,b]['found']==r['repeat']+r['wide']+r['hit']
            assert lead[s,b]['hot']==total[s,b,0]['wide']
        if not r['probes']:continue
        print(s,b,j,r['probes'],*(round(100*r[k]/r['probes'],2) for k in 'repeat wide invalid duplicate previous unique hit distinct alias valid longValid tagMiss'.split()))
specs={
    1373:('1',1,0,[0,164,570,*range(4128,4135)]),
    1374:('1',1,6,[0,164,570,4128,4129,4132]),
    1375:('1',1,0,[0,164,570,4128,*range(4135,4141)]),
    1376:('1',1,0,[0,164,570,4128,*range(4141,4149)]),
    1377:('1',1,6,[0,164,570,4142,4144,4147]),
    1378:('1',1,0,[0,164,570,4128,*range(4149,4157)]),
    1381:('1',1,0,[0,164,570,4128,*range(8224,8236)]),
    1382:('1',1,6,[0,164,570,4128,8226,8232]),
    1385:('1',20,12,[0,164,570,8232]),
    1386:('5',1,8,[0,164,570,8232]),
}
if run in specs:
    mask,width,rounds,modes=specs[run]
    known={(r['set'],r['mode']):r['archive'] for r in rows(1333)}
    samples=defaultdict(dict)
    for r in rows(run):
        s,t,m=r['set'],r['trial'],r['mode']
        assert r['width']==width and min(r['raw'],r['enc'],r['dec'],r['archive'],r['peak'])>0
        if s!='05-extra':
            assert r['raw']==610000000 and r['archive']==known[s,164 if m else 0]
        assert m not in samples[s,t];samples[s,t][m]=r
    classes=[s for s in ['01-easy','02-medium','03-hard','04-random','05-extra'] if s[1] in mask]
    assert samples.keys()=={(s,t) for s in classes for t in range(-int(bool(rounds)),max(1,rounds))}
    if mask=="5":
        with (root/f'hold{run}.csv').open(encoding='utf-8-sig') as f:files=list(csv.DictReader(f))
        hashes={v['sha256'] for v in files}
        assert len(hashes)==len(files)>0
        for manifest in root.glob('hold*.csv'):
            if not manifest.stem[4:].isdigit() or int(manifest.stem[4:])>=run:continue
            with manifest.open(encoding='utf-8-sig') as f:
                assert not hashes.intersection(v.get('sha256') for v in csv.DictReader(f))
        assert {r['raw'] for r in rows(run)}=={sum(int(v['bytes']) for v in files)}
        assert len({r['archive'] for r in rows(run) if r['mode']})==1
    if width==20:
        with (root/f'moved{run}.log').open(encoding='utf-8-sig') as f:checks=list(csv.reader(f))
        pending={(s,t,m) for (s,t),v in samples.items() for m in v if m and (t,m)!=(-1,164)}
        for s,t,m,changed,total in checks:
            pending.remove((s,int(t),int(m)))
            assert 0<=int(changed)<=int(total)
        assert not pending
    for (s,t),v in samples.items():
        shift=max(0,t)%len(modes)
        assert list(v)==modes[shift:]+modes[:shift]
    for s in classes:
        print(s)
        for m in modes:
            trials=range(max(1,rounds))
            vs=[samples[s,t][m] for t in trials]
            print(m,vs[0]['archive'],*[round(median(v[k] for v in vs),3) for k in ('enc','dec')],end=' ')
            for b in (0,570):
                if b not in modes:continue
                ratios=[samples[s,t][m]['enc']/samples[s,t][b]['enc'] for t in trials]
                print(round((median(ratios)-1)*100,2),sum(r<1 for r in ratios),end=' ')
            print()
if run in (1379,1380,1387,1388):
    v=list(rows(run))
    assert len(v)==6000 and v==list(rows(1336))
    print('guard',run,len(v))
if run in (1383,1384):
    classes=['01-easy','02-medium','03-hard','04-random']
    orig={(r['set'],r['group'],r['route']):r for r in rows(1328)}
    lengths={(r['set'],r['mode']):r['archive'] for r in rows(1333)}
    frames=defaultdict(Counter)
    for r in rows(1319):
        frames[r['set']][r['method']]+=r['gap']
        frames[r['set']][4]+=r['refs']
    records=list(rows(run))
    data={(r['set'],r['group'],r['route']):r for r in records}
    assert len(data)==len(records)==80
    total=Counter()
    print('class refs paired orbit15 orbit17 compact fallback unseen lz4 store direct% nonstore%')
    for s in classes:
        for g in range(4):
            for k in range(5):
                r=data[s,g,k]
                assert r['archive']==lengths[s,0 if run==1383 else 164]
                if run==1383 and g<3 and k<3:assert r==orig[s,g,k]
                if run==1383 and g<3 and k>=3:assert r['bytes']==0
        store,standalone,zstd,lz4,refs=[data[s,3,i]['bytes'] for i in range(5)]
        assert standalone==0 and store+zstd+lz4+refs==610000000
        if run==1383:assert [store,standalone,zstd,lz4,refs]==[frames[s][i] for i in range(5)]
        paired,compact,fallback,a,b=[data[s,0,i]['bytes'] for i in range(5)]
        other=zstd-paired-compact-fallback-a-b
        assert other>=0
        v=[refs,paired,a,b,compact,fallback,other,lz4,store]
        total.update(dict(enumerate(v)))
        print(s,*v,round(sum(v[:4])/6100000,3),round(100*sum(v[:4])/max(1,610000000-store),3))
    v=[total[i] for i in range(9)]
    print('total',*v,round(100*sum(v[:4])/sum(v),3),round(100*sum(v[:4])/sum(v[:-1]),3))
if run in (1389,1390):
    def amounts(n):
        records=list(rows(n))
        data={(r['set'],r['group'],r['route']):r for r in records}
        assert len(data)==len(records)==120
        assert [r for r in records if r['group']<4]==list(rows(n-6))
        for s in sorted({r['set'] for r in records}):
            m=[data[s,3,k] for k in range(5)]
            a=[data[s,4,k] for k in range(5)]
            b=[data[s,5,k] for k in range(5)]
            assert sum(x['bytes'] for x in a)+a[0]['items']==m[2]['items']
            assert sum(x['matched'] for x in a)==m[2]['bytes']
            assert a[0]['calls']==m[2]['calls'] and a[3]['calls']==a[4]['calls']
            for k in ('calls','bytes','matched','items'):
                assert sum(x[k] for x in b)==a[3][k]
            metadata=m[0]['archive']-sum(x['items'] for x in m)
            assert metadata>0
            yield s,[m[0]['archive'],metadata,m[4]['items'],m[3]['items'],m[0]['items'],a[0]['items'],
                     *(x['bytes'] for x in a),a[0]['matched'],a[4]['items'],a[3]['matched'],*(x['bytes'] for x in b[:4])]
    print('archive meta refs lz4 store engine zhead raw rle literals sequences matched commands litRaw direct repeated huf reuse')
    old=dict(amounts(1389))
    totals=Counter()
    for s,v in amounts(run):
        assert v[0]==sum(v[1:11])
        print(s,*v)
        delta=[x-y for x,y in zip(old[s],v)]
        totals.update(dict(enumerate(delta)))
        if run==1390:print('saved',*delta)
    print('saved total',*(totals[i] for i in range(18)))
if run in (1391,1392):
    def ledger(n):
        assert list(rows(n))==list(rows(n-2))
        index={}
        with (root/f'ledger{n}.csv').open(encoding='utf-8-sig') as f:
            for r in csv.reader(f):
                assert len(r)==13
                s=r[0]
                i,j,raw,packed,*v=map(int,r[1:])
                assert (s,i,j) not in index and sum(v[:5])+24==packed
                assert v[5]+v[7]<=raw
                index[s,i,j]=[raw,packed,*v]
        for s in sorted({k[0] for k in index}):
            items=[v for k,v in index.items() if k[0]==s]
            summary={(r['group'],r['route']):r for r in rows(n) if r['set']==s}
            a=summary[3,2]
            assert len(items)==a['calls'] and sum(v[0] for v in items)==a['bytes']
            assert sum(v[1] for v in items)==a['items']
            for k in range(5):
                assert sum(v[k+2] for v in items)==summary[4,k]['bytes']
            for k,(route,key) in enumerate([(0,'matched'),(4,'items'),(3,'matched')]):
                assert sum(v[k+7] for v in items)==summary[4,route][key]
        print(n,len(index))
        return index
    z=ledger(run)
    if run==1392:
        ref=ledger(1391)
        assert ref.keys()==z.keys()
        for s in sorted({k[0] for k in z}):
            pairs=[(ref[k],z[k]) for k in z if k[0]==s]
            assert all(x[0]==y[0] for x,y in pairs)
            for tag,subset in [('win',[(x,y) for x,y in pairs if x[1]>y[1]]),
                               ('loss',[(x,y) for x,y in pairs if x[1]<y[1]])]:
                if not subset:continue
                print(s,tag,len(subset),'bytes',sum(x[1]-y[1] for x,y in subset),
                      'match%',round(100*sum(x[7] for x,y in subset)/sum(x[0] for x,y in subset),2),
                      'worst or best',max(abs(x[1]-y[1]) for x,y in subset))
            for limit in [10,25,50,75,95,100]:
                filtered=[(x,y) for x,y in pairs if x[7]*100<=limit*x[0]]
                print(limit,len(filtered),sum(x[1]-y[1] for x,y in filtered))
