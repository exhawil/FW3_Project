import csv,sys
from pathlib import Path
from collections import defaultdict
from statistics import median
p=Path(sys.argv[1])
def read(path):
    with path.open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:(v if k in ('layout','op','set') else float(v) if '.' in v else int(v)) for k,v in r.items()}
assert p.stem in ('1447','1448','1449')
if p.stem=='1449':
    def manifest(path):
        with path.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
    files=manifest(p.parent/'hold1449.csv')
    hashes={r['sha256'] for r in files}
    assert len(hashes)==len(files)>0
    for path in p.parent.glob('hold*.csv'):
        if path.stem[4:].isdigit() and int(path.stem[4:])<1449:
            assert not hashes.intersection(r.get('sha256') for r in manifest(path))
    data=defaultdict(list)
    for r in read(p):data[r['file'],r['frame']].append(r)
    assert list(data)==[(i,j) for i,f in enumerate(files) for j in range((int(f['bytes'])+4194303)//4194304)]
    for (i,j),g in data.items():
        assert [(r['trial'],r['mode']) for r in g]==[(t,(m+i+4+j+t+1)%3) for t in range(-1,6) for m in range(3)]
        assert all(r['us']>0 and all(r[k]==g[0][k] for k in ('raw','packed','baseline','tag')) for r in g)
        assert g[0]['raw']==min(4194304,int(files[i]['bytes'])-j*4194304)
    delta=[sum(g[0]['baseline']-g[0]['packed'] for (a,b),g in data.items() if a==i) for i in range(len(files))]
    print(len(files),len(data),sum(map(len,data.values())),*(sum(g[0][k] for g in data.values()) for k in ('raw','baseline','packed')))
    print('saved',sum(delta),'per file',delta)
    for m in range(3):print(m,sum(median(r['us'] for r in g if r['mode']==m and r['trial']>=0) for g in data.values()))
    sys.exit(0)
if p.stem=='1448':
    expected=[r for r in read(p.parent/'1447.csv') if r['trial']==-1 and r['layout']=='single' and r['codec']==912 and r['op']=='e']
    assert len(expected)==146
    data=defaultdict(list)
    for r in read(p):
        i,m=r['frame'],r['mode']
        assert r['op']=='d' and r['codec']==920+m
        assert all(r[k]==expected[i][k] for k in ('raw','packed','tag'))
        assert r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        if r['layout']=='single':assert r['worker']==r['cpu']==r['end_cpu']==0
        data[r['layout'],r['trial'],m].append(r)
    cfg={'single':4,'parallel':6}
    assert list(data)==[(s,t,(j+3*max(t,0))%8) for s,count in cfg.items() for t in range(-1,count) for j in range(8)]
    assert all([r['frame'] for r in g]==list(range(146)) and len({r['wall'] for r in g})==1 for g in data.values())
    print('restores',sum(map(len,data.values())),'peak MiB',round(max(r['peak'] for g in data.values() for r in g)/1048576,2))
    for s,count in cfg.items():
        for m in range(8):
            times=[data[s,t,m][0]['wall'] for t in range(count)]
            ratio=[times[t]/data[s,t,0][0]['wall'] for t in range(count)]
            print(s,m,round(median(times),3),round(100*(median(ratio)-1),2),sum(x<1 for x in ratio))
    sys.exit(0)
control={r['frame']:r for r in read(p.parent/'1304.csv') if not r['mode']}
data=defaultdict(list)
peak=0
for r in read(p):
    i,m=r['frame'],r['mode']
    assert r['codec']==[659,910,911,912][m]
    assert r['raw']==control[i]['raw'] and r['tag']==control[i]['tag']
    if m<2:assert r['packed']==control[i]['packed']
    if r['layout']=='single':assert r['worker']==r['cpu']==r['end_cpu']==0
    assert r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
    data[r['layout'],r['trial'],m,r['op']].append(r)
    peak=max(peak,r['peak'])
cfg={'single':4,'parallel':8}
assert list(data)==[(s,t,(j+max(0,t))%4,op) for s,rounds in cfg.items() for t in range(-1,rounds) for j in range(4) for op in 'ed']
for (s,t,m,op),rows in data.items():
    assert len(rows)==146 and sum(r['raw'] for r in rows)==610000000
    assert all(r['frame']==i and r['packed']==data['single',-1,m,'e'][i]['packed'] and r['wall']==rows[0]['wall'] for i,r in enumerate(rows))
print('restores',sum(len(v) for k,v in data.items() if k[-1]=='d'),'peak MiB',round(peak/1048576,2))
for m in range(4):
    rows=data['single',-1,m,'e']
    print(m,sum(r['packed'] for r in rows),sum(r['packed']<control[r['frame']]['packed'] for r in rows))
    for s,rounds in cfg.items():
        for op in 'ed':
            times=[data[s,t,m,op][0]['wall'] for t in range(rounds)]
            ratios=[times[t]/data[s,t,0,op][0]['wall'] for t in range(rounds)]
            print(s,op,round(median(times),3),round(100*(median(ratios)-1),2),sum(x<1 for x in ratios))
