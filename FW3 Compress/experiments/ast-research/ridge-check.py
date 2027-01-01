import csv,sys
from pathlib import Path
from collections import defaultdict
from statistics import median
path=Path(sys.argv[1])
root=path.parent
id=int(path.stem)
def rows(n):
    with (root/f'{n}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k in ('layout','op','name') else float(v) if '.' in v else int(v) for k,v in r.items()}
orig={(r['layout'],r['frame'],r['codec']):r for r in rows(1414) if r['op']=='e' and r['trial']==-1}
if id==1443:
    [v]=rows(id)
    assert v['cases']==128*257*32 and min(v.values())>0
    print(v)
if id in (1429,1433):
    [v]=rows(id)
    assert v['cases']==128*32*(len(range(12,160))+len(range(160,2049,41)))
    assert min(v.values())>0
    print(v)
spec={
    1415:('03-hard',2,list(range(1,25))),
    1416:('03-hard',2,[1,17,22,*range(25,41)]),
    1419:('03-hard',2,[25,*range(41,65)]),
    1421:('03-hard',1,[25,*range(65,97)]),
    1431:('03-hard',1,list(range(97,129))),
    1437:('03-hard',1,list(range(129,162))),
    1439:('03-hard',1,[97,129,*range(162,194)]),
}
if id in spec:
    s,rounds,modes=spec[id]
    choices=[659,1414,*modes]
    frames=[i for i in range(146) if orig[s,i,659]['tag']==151]
    changed={i for i in frames if orig[s,i,659]['packed']!=orig[s,i,1414]['packed']}
    out=defaultdict(dict)
    for r in rows(id):
        i,m,t=r['frame'],r['mode'],r['trial']
        assert r['tag']==151 and r['raw']==orig[s,i,659]['raw']
        assert min(r[k] for k in ['enc','dec','cycles','packed'])>0
        if m in (659,1414,45,73) or m<=3 or 25<=m<=28:assert r['packed']==orig[s,i,659 if m==659 else 1414]['packed']
        assert m not in out[i,t]
        out[i,t][m]=r
    assert out.keys()=={(i,t) for i in frames for t in range(-int(bool(rounds)),max(1,rounds))}
    for (i,t),group in out.items():
        if id==1416:
            for m in (29,30,31,32):assert group[m]['packed']==group[17]['packed']
            for m in (33,34,35,36):assert group[m]['packed']==group[22]['packed']
            for m in (38,39,40):assert group[m]['packed']==group[37]['packed']
        shift=(i+max(t,0))%len(choices)
        assert list(group)==choices[shift:]+choices[:shift]
        assert all(r['packed']==out[i,0][m]['packed'] for m,r in group.items())
    print(len(frames),len(changed),len(out)*len(choices))
    if id in (1431,1437,1439):
        for r in rows(1430):
            if r['codec']==757:assert r['packed']==out[r['frame'],0][97 if id==1431 else 129]['packed']
        if id==1439:
            assert all(v[97]['packed']==v[129]['packed'] for v in out.values())
    print('id saved-659 saved-1414 smaller bigger changed-us Mcycles all-us decode-us')
    for m in choices:
        sizes=[out[i,0][659]['packed']-out[i,0][m]['packed'] for i in frames]
        diff=sum(out[i,0][1414]['packed']-out[i,0][m]['packed'] for i in frames)
        def cost(key,ids):
            return sum(median(out[i,t][m][key] for t in range(max(1,rounds))) for i in ids)
        print(m,sum(sizes),diff,sum(x>0 for x in sizes),sum(x<0 for x in sizes),round(cost('enc',changed)),round(cost('cycles',changed)/1e6,2),round(cost('enc',frames)),round(cost('dec',frames)))
edges={1420:1417,1424:1422,1426:1425,1434:1432,1441:1440}
if id in edges:
    trial=list(rows(id))
    expected=[(c+d,p,m) for c in (4096,32768,65536,131072,262144,1048576,4194304)
        for d in (-17,-8,-1,0,1,8,17) if c+d<=4194304 for p in range(9) for m in (659,edges[id])]
    assert [(r['raw'],r['pattern'],r['codec']) for r in trial]==expected and {r['tag'] for r in trial}=={151,243}
    changed=defaultdict(int)
    for a,b in zip(trial[::2],trial[1::2]):
        assert a['tag']==b['tag'] and min(a['packed'],b['packed'])>10
        if a['packed']!=b['packed']:
            assert a['tag']==151
            changed[a['pattern']]+=1
    assert changed[7]
    print('edges',len(trial),dict(changed))
full={1417:(1417,True,False),1418:(1417,True,True),1422:(1422,False,False),1423:(1422,False,True),
      1425:(1425,False,False),1427:(1425,False,False),1428:(1425,False,True),
      1432:(1432,True,False),1435:(1432,True,True),1436:(1432,True,False),
      1440:(1440,False,False),1442:(1440,False,True),1444:(1440,False,True)}
if id in full:
    candidate,same,extra=full[id]
    prior=757 if id in (1427,1428,1432,1435,1436,1440,1442,1444) else 1414
    if prior==757:
        orig.update({(r['layout'],r['frame'],757):r for r in rows(1266) if r['op']=='e' and r['trial']==-1 and r['codec']==757})
    config={'extra1':6,'extra20':9} if extra else {'hard1':6,'03-hard':12,'01-easy':3,'02-medium':3,'04-random':3}
    n=610000000
    if id in (1427,1432):config={'hard1':9,'03-hard':18}
    if extra:
        with (root/f'hold{id}.csv').open(encoding='utf-8-sig') as f:files=list(csv.DictReader(f))
        hashes={v['sha256'] for v in files}
        assert len(hashes)==len(files)>0
        for prev in root.glob('hold*.csv'):
            if not prev.stem[4:].isdigit() or int(prev.stem[4:])>=id:continue
            with prev.open(encoding='utf-8-sig') as f:assert not hashes.intersection(v.get('sha256') for v in csv.DictReader(f))
        n=sum(int(r['bytes']) for r in files)
        print('fresh',len(files),n)
    by=defaultdict(list)
    peak=0
    for r in rows(id):
        s,t,m,op=r['layout'],r['trial'],r['mode'],r['op']
        assert r['codec']==(659,prior,candidate)[m] and r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        if s.endswith('1'):assert r['worker']==r['cpu']==r['end_cpu']==0
        by[s,t,m,op].append(r)
        peak=max(peak,r['peak'])
    assert list(by)==[(s,t,(j+max(0,t))%3,op) for s,times in config.items() for t in range(-1,times) for j in range(3) for op in 'ed']
    print('restores',sum(len(v) for k,v in by.items() if k[-1]=='d'),'peak MiB',round(peak/2**20,2))
    total=[0]*3
    for s,times in config.items():
        ref=[by[s,-1,m,'e'] for m in range(3)]
        if id==1440 and s=='03-hard':
            screen={r['frame']:r['packed'] for r in rows(1439) if r['mode']==180 and r['trial']==0}
            assert len(screen)==len(ref[2]) and all(r['packed']==screen[i] for i,r in enumerate(ref[2]))
        if id in (1422,1425,1427) and s=='03-hard':
            screen={r['frame']:r['packed'] for r in rows(1421) if r['mode']==(69 if id==1422 else 70) and r['trial']==0}
            assert len(screen)==len(ref[2]) and all(r['packed']==screen[i] for i,r in enumerate(ref[2]))
        old={'hard1':'03-hard','02-medium':'parallel'}.get(s,s)
        for m,frames in enumerate(ref):
            assert sum(x['raw'] for x in frames)==n and len(frames)==(n+4194303)//4194304
            if not s.endswith('1'):total[m]+=sum(x['packed'] for x in frames)
            for i,r in enumerate(frames):
                if not extra and m<2:
                    a=orig[old,i,r['codec']]
                    assert all(r[k]==a[k] for k in ('packed','raw','tag'))
                if s in ('03-hard','extra20'):assert r['packed']==by['hard1' if not extra else 'extra1',-1,m,'e'][i]['packed']
                if same and m==2:assert r['packed']==ref[1][i]['packed']
                if r['tag']!=151:assert r['packed']==ref[0][i]['packed']
            for t in range(-1,times):
                for op in 'ed':
                    v=by[s,t,m,op]
                    assert len(v)==len(frames) and len({r['wall'] for r in v})==1
                    assert all(r['frame']==i and all(r[k]==frames[i][k] for k in ('raw','packed','tag')) for i,r in enumerate(v))
        print(s,*(sum(r['packed'] for r in v) for v in ref))
        changed={i for i in range(len(ref[0])) if ref[0][i]['packed']!=ref[1][i]['packed']}
        print('changed',len(changed),'new vs',prior,sum(a['packed']!=b['packed'] for a,b in zip(ref[1],ref[2])))
        for op in 'ed':
            alltimes=[[by[s,t,m,op][0]['wall'] for t in range(times)] for m in range(3)]
            print(op,*(round(median(v),3) for v in alltimes),end=' ')
            for b in (0,1):
                ratio=[x/y for x,y in zip(alltimes[2],alltimes[b])]
                print(round((median(ratio)-1)*100,2),sum(x<1 for x in ratio),'/',times,end=' ')
            print()
        if changed:
            print('Mcycles on previously changed',*(round(median(sum(g['cycles'] for g in by[s,t,m,'e'] if g['frame'] in changed) for t in range(times))/1e6,3) for m in range(3)))
    print('total',*total)
