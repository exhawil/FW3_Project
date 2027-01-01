import csv,sys
from pathlib import Path
from statistics import median
from collections import Counter,defaultdict
root=Path(sys.argv[1]).parent
run=int(Path(sys.argv[1]).stem)
def rows(n):
    with (root/f'{n}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k=='set' else float(v) if '.' in v else int(v) for k,v in r.items()}
if run==1346:
    ref={r['mode']:r['archive'] for r in rows(1340)}
    g={}
    for r in rows(run):
        k=r['trial'],r['mode'],r['route']
        assert r['set']=='01-easy' and r['archive']==ref[k[1]] and k not in g
        assert r['raw']>=r['matched']>=r['seq']*4 and r['enc']>=r['ns']
        g[k]=r
    modes=(0,164,180)
    assert g.keys()=={(t,m,i) for t in range(-1,6) for m in modes for i in range(4)}
    for m in modes:
        for i in range(4):
            samples=[g[t,m,i] for t in range(6)]
            assert all(len({r[j] for r in samples})==1 for j in ['raw','calls','matched','seq','zero','short','long','rep'])
            print(m,i,*(samples[0][j] for j in ['calls','raw','matched','seq','zero','short','rep']),
                  round(median(r['ns'] for r in samples)/1e6,3))
        for label in ['total','search','other']:
            def time(t,m):
                entire=g[t,m,0]['enc']
                search=sum(g[t,m,i]['ns'] for i in range(4))
                assert len({g[t,m,i]['enc'] for i in range(4)})==1 and search<entire
                return dict(total=entire,search=search,other=entire-search)[label]/1e6
            print(m,label,round(median(time(t,m) for t in range(6)),3),'paired difference',
                  round(median(time(t,m)-time(t,0) for t in range(6)),3))
elif run in (1336,1342,1343):
    seen=set();total=Counter()
    for r in rows(run):
        key=r['bits'],r['case']
        assert key not in seen and r['seq']*4<=r['matched']<=r['raw']-r['tail']
        seen.add(key);total.update(r)
    assert seen=={(w,t) for w in [15,17] for t in range(3000)}
    print('guard',len(seen),total['raw'],total['seq'],total['matched'])
elif run>=1330:
    standard={'01-easy':52647496,'02-medium':267257680,'03-hard':598918566,'04-random':610072001}
    groups=defaultdict(dict)
    for r in rows(run):
        k=r['set'],r['width'],r['trial']
        assert r['mode'] not in groups[k] and min(r['archive'],r['enc'],r['dec'],r['peak'])>0
        if k[0] in standard:
            assert r['raw']==610000000
            if not r['mode'] and k[1]==1:assert r['archive']==standard[k[0]]
        groups[k][r['mode']]=r
    assert groups
    specs={
        1330:('1',1,0,[0,32,33,34,35,36,37,38,39,40,42,44,46,48,52,53,54]),
        1331:('1',1,0,[0,53,*range(96,108)]),
        1332:('1',1,0,[0,96,*range(160,168)]),
        1333:('1234',1,0,[0,132,164]),
        1334:('12',1,6,[0,164,420]),
        1335:('5',1,6,[0,164,420]),
        1337:('12',20,9,[0,164,420]),
        1338:('1',1,4,[0,164]),
        1339:('1',1,0,[0,164,168,169,172,173,176,177,180,181,184,185,188,189]),
        1340:('1',1,8,[0,164,180,181]),
        1341:('1',20,12,[0,164,180,181]),
        1344:('234',1,0,[0,180,181]),
        1345:('5',1,6,[0,180,181]),
    }
    if run in specs:
        mask,width,rounds,modes=specs[run]
        assert groups.keys()=={(name,width,t) for name in [*standard,'05-extra'] if name[1] in mask for t in range(-1 if rounds else 0,max(1,rounds))}
        for (s,w,t),g in groups.items():
            shift=max(t,0)%len(modes)
            assert list(g)==modes[shift:]+modes[:shift]
    if run in (1335,1345):
        with (root/f'hold{run}.csv').open(encoding='utf-8-sig') as f:items=list(csv.DictReader(f))
        assert len({v['sha256'] for v in items})==len(items)
        assert {r['raw'] for r in rows(run)}=={sum(int(v['bytes']) for v in items)}
        for file in root.glob('hold*.csv'):
            if not file.stem[4:].isdigit() or int(file.stem[4:])>=run:continue
            with file.open(encoding='utf-8-sig') as f:
                previous={v.get('sha256') for v in csv.DictReader(f)}
            assert not previous.intersection(v['sha256'] for v in items)
    for s,w in sorted(set(k[:2] for k in groups)):
        g={t:v for (x,y,t),v in groups.items() if (x,y)==(s,w)}
        assert set(g)==set(range(min(g),max(g)+1)) and 0 in g and 0 in g[0]
        assert all(v.keys()==g[0].keys() for v in g.values())
        print(s,w,'rounds',max(g)+1)
        for m in g[0]:
            z=[v[m]['archive'] for v in g.values()]
            p=[v[0]['archive']-v[m]['archive'] for v in g.values()]
            assert max(z)==min(z)
            if run in (1340,1341):
                assert min(z)==next(r['archive'] for r in rows(1339) if (r['set'],r['mode'])==(s,m))
            if run==1337:
                assert min(z)==next(r['archive'] for r in rows(1334) if (r['set'],r['mode'])==(s,m))
            if run==1338:
                assert min(z)==next(r['archive'] for r in rows(1334) if (r['set'],r['mode'])==(s,m))
            out=[m,median(z),median(p)]
            for item in ['enc','dec']:
                values=[v[m][item] for t,v in g.items() if t>=0]
                rel=[v[m][item]/v[0][item]-1 for t,v in g.items() if t>=0]
                out.extend([round(median(values),3),round(median(rel)*100,2),sum(a<0 for a in rel)])
            print(*out)
if run==1329:
    tally=defaultdict(Counter)
    profile=defaultdict(Counter)
    for r in rows(run):
        s=r.pop('set');route=r.pop('route')
        assert r['matched']<=r['raw'] and r['seq']*4<=r['matched']
        r['calls']=1
        tally[s,min(route,2)].update(r)
        profile[s,route,r['hash'],r['chain'],r['key']].update(r)
    for r in rows(1327):
        if r['route']<3:
            v=tally[r['set'],r['route']]
            for a,b in zip(('calls','bytes','matched','items'),('calls','raw','matched','seq')):
                assert r[a]==v[b]
    for k,r in sorted(profile.items(),key=lambda x:-x[1]['ns']):
        if r['raw']<1000000:continue
        print(*k,r['calls'],r['raw'],r['seq'],round(r['ns']/1e6,2),*(round(100*r[j]/max(1,r['seq']),2) for j in ['zero','one','two','rep','short','long','directZero','same','second','third','near','far','shift','other']))
