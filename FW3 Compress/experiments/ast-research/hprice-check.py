from pathlib import Path
import csv,sys
from collections import Counter,defaultdict
from statistics import median
path=Path(sys.argv[1]);run=int(path.stem)
def rows(id):
    with (path.parent/(str(id)+'.csv')).open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k in ('set','op','layout') else float(v) if '.' in v else int(v) for k,v in r.items()}
base={(r['set'],r['frame']):r for r in rows(1295) if r['mode']==0}
assert len(base)==584
if run in (1327,1328):
    archive={r['set']:r['archive'] for r in rows(1319)}
    totals=defaultdict(Counter)
    keys=set()
    for r in rows(run):
        s=r['set'];i=r['route'];group=r.get('group',0)
        assert (s,group,i) not in keys
        keys.add((s,group,i))
        assert archive[s]==r['archive'] and 0<=i<5 and r['matched']<=r['bytes']
        for k in [s,'all']:
            v=totals[k,group,i]
            for col in ['calls','bytes','matched','items']:v[col]+=r[col]
            v['records']+=1
    assert keys=={(s,g,i) for s in archive for g in range(3 if run==1328 else 1) for i in range(5)}
    for s in [*archive,'all']:
        for i in range(5):
            if run==1327:assert totals[s,0,i]['records']==(4 if s=='all' else 1)
    for (s,g,i),v in totals.items():
        if s=='all':print(g,i,*v.values())
    if run==1328:
        for r in rows(1327):
            for k in ['calls','bytes','matched','items']:
                assert r[k]==sum(totals[r['set'],g,r['route']][k] for g in range(3))
        for s in [*archive,'all']:
            z=sum(r['gap'] for r in rows(1319) if r['method']==2 and s in (r['set'],'all'))
            a=[totals[s,0,i]['bytes'] for i in range(3)]
            assert sum(a)<=z
            print(s,z,*a,z-sum(a),*[round(100*x/z,3) for x in a if z])
        data=list(rows(1319))
        raw=sum(r['raw'] for r in data)
        active=raw-sum(r['gap'] for r in data if r['method']==0)
        assert raw==2440000000 and active==1325799706
        own=sum(r['refs'] for r in data)+totals['all',0,0]['bytes']
        combined=own+totals['all',0,1]['bytes']
        for n in (own,combined):print(n,'all / excluding store',*[round(100*n/d,4) for d in (raw,active)])
if run==1322:
    expected={(r['set'],r['frame']):r['packed'] for r in rows(1320) if r['mode']==20}
    seen=set()
    for r in rows(run):
        k=r['set'],r['frame']
        assert k not in seen and (r['prior'],r['packed'],r['raw'])==(base[k]['packed'],expected[k],base[k]['raw'])
        seen.add(k)
    assert seen==base.keys()
    print('cross decode and identical fixed encoders',len(seen),sum(expected.values()))
if run in (1323,1325):
    dev=run==1323
    expected={(r['set'],r['frame']):r['packed'] for r in rows(1320) if r['mode']==20}
    if not dev:
        with (path.parent/f'hold{run}.csv').open(encoding='utf-8-sig') as f:
            sizes={'file'+str(i):int(r['bytes']) for i,r in enumerate(csv.DictReader(f))}
        assert sizes
    else:sizes={f'{s}-{w}':610000000 for s in ['01-easy','02-medium'] for w in (1,20)}
    time={};frames=defaultdict(list);packed={};cycles=Counter()
    for r in rows(run):
        l,t,c,o,i=(r[k] for k in ['layout','trial','codec','op','frame'])
        k=l,t,c,o;f=l,c,i
        assert i==len(frames[k]) and r['mode']==[659,1322,1323].index(c)
        assert 0<r['wall']==time.setdefault(k,r['wall']) and r['start']<=r['stop']<=r['wall']
        assert 0<r['packed']==packed.setdefault(f,r['packed'])
        assert r['raw']==min(4194304,sizes[l]-4194304*i)
        if dev:
            key=l.rsplit('-',1)[0],i
            assert r['packed']==(base[key]['packed'] if c==659 else expected[key])
        frames[k].append(i);cycles[k]+=r['cycles']
    codecs=(659,1322,1323)
    rounds=lambda l:9 if l.endswith('-20') else 6
    assert time.keys()=={(l,t,c,o) for l in sizes for t in range(-1,rounds(l)) for c in codecs for o in 'ed'}
    for k,v in frames.items():assert len(v)==(sizes[k[0]]+4194303)//4194304
    total=Counter()
    for l in sizes:
        n=rounds(l)
        z=[sum(x for (s,m,i),x in packed.items() if (s,m)==(l,c)) for c in codecs]
        assert z[1]==z[2]
        print(l,z[0],z[0]-z[1])
        total['saved']+=z[0]-z[1]
        for o in 'ed':
            v=[[time[l,t,c,o] for t in range(n)] for c in codecs]
            for j,x in enumerate(v):total[o,j]+=median(x)
            if dev:
                print(o,'ms',*(round(median(x),3) for x in v),'paired % and wins vs 659,1323',*[
                    (round(100*median(a/b-1 for a,b in zip(v[1],v[j])),2),sum(a<b for a,b in zip(v[1],v[j]))) for j in (0,2)],
                    'Mcycles',*(round(median(cycles[l,t,c,o] for t in range(n))/1e6,1) for c in codecs))
    if not dev:print('saved',total['saved'],'sum ms',*[round(total[o,j],3) for o in 'ed' for j in range(3)])
if run==1324:
    seen=set();counts=Counter()
    for r in rows(run):
        op,id,n=(int(r[k]) for k in ('op','id','n'))
        assert (op,id,n) not in seen and r['tests']==(6 if op<2 else 1)
        seen.add((op,id,n));counts[op]+=1
    assert counts=={0:448,1:5236,2:540}
    for i in range(4):assert all((0,i,n) in seen for n in [1,65535,65536,131071,131072])
    for i in range(44):assert all((1,i,n) in seen for n in [12,1023,1024,131071,131072])
    for i in range(9):assert all((2,i,n) in seen for n in [64,4096,131072,4194304])
    print('histograms, writes, guarded frames',counts[0]*6,counts[1]*6,counts[2])
if run in (1321,1326):
    if run==1326:
        from itertools import zip_longest
        for a,b in zip_longest(rows(1321),rows(1326)):
            assert a and b
            del a['us'],b['us']
            assert a==b
    target={(r['set'],r['frame']):r['packed'] for r in rows(1320) if r['mode']==20}
    groups=defaultdict(dict);samples={}
    for r in rows(run):
        k=r['set'],r['frame'];assert r['packed']==target[k]
        g=(*k,int(r['op']),r['bucket'])
        assert (r['blocks'],r['lits'])==samples.setdefault(g,(r['blocks'],r['lits']))
        trial=r['trial'],r['mode']
        assert trial not in groups[g]
        groups[g][trial]=r['us']
    for k,v in groups.items():
        assert set(v)=={(t,m) for t in range(-1,0 if k[1]%4 else 7) for m in range(7)}
    for op in [0,1]:
        a=[g for g in groups if g[2]==op]
        print(op,'blocks',sum(samples[g][0] for g in a),'lits',sum(samples[g][1] for g in a))
        for bucket in [-1,0,1,2,3]:
            selected=[g for g in a if not g[1]%4 and bucket in (-1,g[3])]
            values=[sum(median(groups[g][t,m] for t in range(7)) for g in selected) for m in range(7)]
            print(bucket,round(values[0]/1000,3),*(round((x/values[0]-1)*100,2) for x in values[1:]))
if run==1319:
    expected={'01-easy':52647496,'02-medium':267257680,'03-hard':598918566,'04-random':610072001}
    totals=defaultdict(Counter)
    ix=Counter()
    for r in rows(run):
        s=r['set'];key=s,r['record']
        assert r['archive']==expected[s] and r['frame']==ix[key]
        ix[key]+=1
        assert r['refs']+r['gap']==r['raw'] and r['method'] in range(4)
        if r['refs']:assert r['filter']==128
        for k in (s,'all'):
            c=totals[k]
            for j in ['raw','bytes','refs']:c[j]+=r[j]
            c['frames']+=1;c[r['method']]+=r['gap']
    for k in [*expected,'all']:
        c=totals[k];n=c['raw']
        assert n==610000000*(4 if k=='all' else 1)
        assert c['refs']+sum(c[j] for j in range(4))==n
        assert c['bytes']<(expected[k] if k!='all' else sum(expected.values()))
        print(k,c['frames'],n,*(c[j] for j in ['refs',0,1,2,3]),*(round(100*c[j]/n,3) for j in ['refs',0,1,2,3]))
if run in (1317,1320):
    grid=defaultdict(dict)
    for r in rows(run):
        key=r['set'],r['frame'];m=r['mode'];ref=base[key]
        assert key not in grid[m] and r['raw']==ref['raw'] and min(r['enc'],r['dec'],r['packed'])>0
        if not m:assert r['identical']
        if r['identical']:assert r['packed']==ref['packed']
        grid[m][key]=r
    assert set(grid)==({0,1,2,4,7,8,16,32,64,128} if run==1317 else {0,20,28})
    for m,v in sorted(grid.items()):
        assert v.keys()==base.keys()
        diff={k:base[k]['packed']-r['packed'] for k,r in v.items()}
        print(m,sum(diff.values()),sum(x>0 for x in diff.values()),sum(x<0 for x in diff.values()),
              sum(not r['identical'] for r in v.values()),
              *(sum(x for k,x in diff.items() if k[0]==name) for name in sorted({k[0] for k in v})))
def same(r):
    key=r['set'],r['frame']
    assert all(base[key][k]==r[k] for k in ['raw','packed'])
    return key
if run==1318:
    totals=defaultdict(Counter);frames=set()
    sparse={(r['set'],r['frame']):r['commands'] for r in rows(1296) if r['kind']==3}
    for r in rows(run):
        key=same(r)
        assert key not in frames and r['tag']==base[key]['tag']
        frames.add(key)
        assert not r['stock']
        if key in sparse:
            assert r['method']==139 and not r['plain']+r['normalized']
            lane='sparse' if sparse[key] else 'store'
        else:
            assert r['method']==175 and r['plain']+r['normalized']==r['raw']
            assert r['normalized']==(r['raw'] if r['tag']==243 else 0)
            lane='normalized' if r['tag']==243 else 'plain'
        for l in [lane,r['set'],'all']:
            totals[l].update(frames=1,raw=r['raw'],packed=r['packed'],blocks=r['plainBlocks']+r['normBlocks'],
                  found=r['plainMatches']+r['normMatches'],records=sparse.get(key,0))
    assert frames==base.keys()
    for k,v in totals.items():print(k,*v.values())
if run==1316:
    g=defaultdict(list)
    for r in rows(run):
        key=same(r)
        if r['id']==-1:assert not r['start'] and key not in g;g[key]=[];continue
        assert r['id']==len(g[key]) and r['start']<=r['stop'] and r['kind']<4
        g[key].append(r)
    assert g.keys()==base.keys()
    for s in sorted(set(k[0] for k in base)):
        v=[r for k,group in g.items() if k[0]==s for r in group]
        if not v:continue
        print(s,len(v),'raw/rle/new/rep',*(sum(r['kind']==j for r in v) for j in range(4)))
        print('prev,valid,sampleRejected,countRejected,emittedRaw,aboveMinGain',*(sum(bool(fn(r)) for r in v) for fn in [
             lambda r:r['prev'],lambda r:r['valid'],lambda r:r['sample'] and not r['hist'],
             lambda r:r['hist'] and r['peak']<r['lits'] and not r['build'] and not r['emit'],
             lambda r:r['emit'] and not r['kind'],lambda r:r['encoded'] and not r['kind']]))
        print('more costly reuse',sum(max(0,r['oldest']-r['newest']-r['tree']) for r in v if r['oldest']))
        u=[r for r in v if r['build'] and r['emit'] and r['hist']]
        def ticks(r):return [r[b]-r[a] for a,b in zip(['start','hist','build','emit'],['hist','build','emit','stop'])]
        d=[sum(a) for a in zip(*(ticks(x) for x in u))]
        print('phase share',len(u),*[round(t*100/sum(d),2) for t in d])
