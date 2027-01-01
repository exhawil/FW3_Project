import csv,sys
from pathlib import Path
from collections import defaultdict
from statistics import median
path=Path(sys.argv[1])
def read(name):
    with (path.parent/(str(name)+'.csv')).open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k in ('set','layout','op') else float(v) if '.' in v else int(v) for k,v in r.items()}
def readbase(name):
    out={}
    for r in read(name):
        k=r['set'],r['frame'],r['mode']
        assert k not in out
        out[k]=r
    return out
run=int(path.stem)
if run==1315:
    ref=readbase(1306)
    orig={r['frame']:r['bytes'] for r in read(1305) if r['mode']==8}
    by=defaultdict(list);changes=[]
    for r in read(run):
        group=by[r['frame']]
        assert len(group)==r['id'];group.append(r)
        if r['predicted']!=r['actual'] or r['kind0']!=r['kind1']:changes.append(r)
    assert len(by)==146
    for i,group in by.items():
        assert sum(r['predicted']-r['actual'] for r in group)==orig[i]-ref['02-medium',i,2]['packed']
    print(sum(len(g) for g in by.values()),len(changes),changes[:6])
if run==1314:
    x=list(read(run))
    assert len(x)==56 and len({(r['mode'],r['frame']) for r in x})==56
    assert all(len([r for r in x if r['tag']==tag and r['mode']==m])==4 for tag in (151,243) for m in range(7))
    assert all(r['rejected']==7 and r['side']>1 for r in x)
    print(len(x)*2,sum(r['rejected'] for r in x))
if run==1313:
    v=list(read(run))
    assert len(v)==6 and {(r['workers'],r['mode']) for r in v}=={(w,m) for w in [1,20] for m in [659,912,921]}
    for r in v:
        assert r['packed']==(236699122 if r['mode']==659 else 235911400)
        print(r['workers'],r['mode'],round(r['working']/1048576,2),round(r['commit']/1048576,2))
if run in (1311,1312):
    base=readbase(1306)
    slots=[659,912,921]
    rounds={'single':6,'parallel':9}
    if run==1312:
        with (path.parent/'hold1312.csv').open(encoding='utf-8-sig') as f:manifest=list(csv.DictReader(f))
        assert len({r['sha256'] for r in manifest})==len(manifest)>0
        rounds={f'file{i}':6 for i in range(len(manifest))}
    logs=defaultdict(list);ref={}
    for r in read(run):
        l,t,c,op,i=(r[k] for k in ('layout','trial','codec','op','frame'))
        v=logs[l,t,c,op]
        assert l in rounds and -1<=t<rounds[l] and op in ('e','d')
        assert i==len(v) and (not v or v[0]['wall']==r['wall']) and r['wall']>0
        assert slots[r['mode']]==c and 0<=r['worker']<(20 if l=='parallel' else 1)
        values=tuple(r[k] for k in ('tag','raw','packed'))
        assert values==ref.setdefault((l,i,c!=659),values)
        if run==1311:
            expected=base['02-medium',i,0 if c==659 else 2]
            assert values==tuple(expected[k] for k in ('tag','raw','packed'))
        v.append(r)
    assert len(logs)==sum(n+1 for n in rounds.values())*6
    for ix,(l,n) in enumerate(rounds.items()):
        size=610000000 if run==1311 else int(manifest[ix]['bytes'])
        assert all(sum(x['raw'] for x in v)==size for (name,t,c,op),v in logs.items() if name==l)
    for g in ([['single'],['parallel']] if run==1311 else [list(rounds)]):
        for c in slots:
            def size(l,id):return sum(r['packed'] for r in logs[l,0,id,'e'])
            print(g[0],c,sum(size(l,c) for l in g),end=' ')
            for op in ['e','d']:
                def wall(l,t,id):return logs[l,t,id,op][0]['wall']
                print(op,round(sum(median(wall(l,t,c) for t in range(rounds[l])) for l in g),3),end=' ')
                for other in (659,912):
                    ratios=[wall(l,t,c)/wall(l,t,other) for l in g for t in range(rounds[l])]
                    print(round((median(ratios)-1)*100,2),sum(x<1 for x in ratios),end=' ')
            print()
        if run==1312:
            for l in g:print(l,size(l,659)-size(l,921))
if run==1310:
    tests=list(read(run))
    assert len(tests)==264
    assert {(r['raw'],r['pattern']) for r in tests}=={(n+d,p) for n in [64,4096,65536,131072,262144,1048576,4194304] for d in [-17,-1,0,1,17] if n+d<=4194304 for p in range(8)}
    assert all(r['rejected']==12 and r['packed']>10 for r in tests)
    print(len(tests),sum(r['rejected'] for r in tests),sum(r['method']==182 for r in tests),sum(r['tag']==243 for r in tests))
if run in (1308,1309):
    groups=defaultdict(list)
    sizes=readbase(1306)
    for r in read(run):
        key=r['set'],r['frame']
        m=r['mode'];v=groups[key,m]
        assert -2<=m<=6 and r['trial']==len(v)-1
        assert r['packed']==sizes[(*key,0 if m==-2 else 2)]['packed']
        assert min(r['enc'],r['dec'])>0
        v.append(r)
    assert len(groups)==(584 if run==1308 else 37)*6
    timed=[('02-medium',i) for i in range(0,146,4)]
    assert all(len(v)==(7 if run==1309 else 6 if key in timed else 1) for (key,m),v in groups.items())
    for m in range(-2,4) if run==1308 else [-2,-1,1,4,5,6]:
        print(m,end=' ')
        for op in ('enc','dec'):
            def cost(k,id):return median(x[op] for x in groups[k,id][1:])
            print(op,round(sum(cost(k,m) for k in timed)/1000,3),sum(cost(k,m)<cost(k,-1) for k in timed),end=' ')
        print()
if run==1306:
    baseline=readbase(1295);test=readbase(run)
    prior={(r['frame'],r['mode']):r['bytes'] for n in [1304,1305] for r in read(n)}
    assert len(test)==3*584
    for name in ('01-easy','02-medium','03-hard','04-random'):
        for m in [0,1,2]:
            sizes=[];diff=[];gap=[]
            for i in range(146):
                ref=baseline[name,i,0]
                r=test[name,i,m]
                assert ref['tag']==r['tag'] and r['raw']==ref['raw']
                assert r['packed']>0 and r['method'] in (139,180+m if m else 175)
                if not m or r['method']==139:assert r['packed']==ref['packed']
                sizes.append(r['packed']);diff.append(ref['packed']-r['packed'])
                if name=='02-medium' and m:gap.append(prior[i,8 if m==2 else 0]-r['packed'])
            print(name,m,sum(sizes),sum(diff),sum(x>0 for x in diff),sum(gap),sum(x!=0 for x in gap))
if run==1307:
    sizes=readbase(1306)
    slots=[659,910,911,912]
    logs=defaultdict(list)
    for r in read(run):
        l,t,c,op=r['layout'],r['trial'],r['codec'],r['op']
        i=r['frame']
        ref=sizes['02-medium',i,max(0,c-910)]
        assert all(ref[k]==r[k] for k in ('tag','raw','packed'))
        v=logs[l,t,c,op]
        assert i==len(v) and (not v or r['wall']==v[0]['wall'])
        assert slots[r['mode']]==c and 0<=r['worker']<(1 if l=='single' else 20)
        v.append(r)
    assert len(logs)==14*len(slots)*2 and all(len(v)==146 for v in logs.values())
    for layout,n in [('single',4),('parallel',8)]:
        for op in ['e','d']:
            def seq(c):return [logs[layout,t,c,op][0]['wall'] for t in range(n)]
            for c in slots:
                ratio=[x/y for x,y in zip(seq(c),seq(659))]
                print(layout,op,c,round(median(seq(c)),3),round(100*(median(ratio)-1),2),sum(x<1 for x in ratio),
                     *(round(median(sum(r['cycles'] for r in logs[layout,t,c,op] if r['tag']==tag) for t in range(n))/1e6,1) for tag in [151,243]))
