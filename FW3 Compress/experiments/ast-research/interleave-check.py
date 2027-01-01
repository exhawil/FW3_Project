from collections import defaultdict, Counter
from pathlib import Path
from statistics import median
import sys,csv
p=Path(sys.argv[1])
id=int(p.stem)
def rows(n):
    with (p.parent/f'{n}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k in ('layout','op') else float(v) if '.' in v else int(v) for k,v in r.items()}
orig={r['frame']:r for r in rows(1447) if r['codec']==912 and r['layout']=='single' and r['op']=='e' and r['trial']==-1}
assert len(orig)==146
if id==1450:
    parts=defaultdict(list)
    tot=defaultdict(Counter)
    for r in rows(id):
        i=r['frame']
        assert all(r[k]==orig[i][k] for k in ('raw','packed','tag'))
        assert r['part']==len(parts[i]) and r['type'] in (0,1,2) and min(r.values())>=0
        parts[i].append(r)
        if r['type']<2:group='outside'
        else:
            assert r['tokens']+r['pairs']==r['literals']<=131072 and r['escapes']+r['pairs']<=r['tokens']
            assert r['wire']>=15+r['tbytes']+r['ebytes']+r['commands'] and r['tail']<=3
            group='raw' if r['tokens']==r['tbytes'] else 'rle' if r['tbytes']==1 else 'huff'
        tot[group].update(r)
        tot[group]['parts']+=1
    assert parts.keys()==orig.keys()
    assert all(sum(x['wire'] for x in parts[i])==v['packed'] for i,v in orig.items())
    for g,t in tot.items():print(g,{k:t[k] for k in ('parts','wire','tokens','tbytes','escapes','ebytes','pairs','literals','commands','tail')})
    print('huffman coverage',tot['huff']['tokens']/sum(x['tokens'] for x in tot.values()))
elif id in (1451,1467):
    if id==1467:
        orig={r['frame']:r for r in rows(1466) if r['codec']==1466 and r['layout']=='single' and r['op']=='e' and r['trial']==-1}
        assert len(orig)==146
    by=defaultdict(list)
    for r in rows(id):
        i,m=r['frame'],r['mode']
        assert r['codec']==920+m and r['op']=='d'
        if id==1467:assert r['packed']==orig[i]['packed']
        assert r['raw']==orig[i]['raw'] and r['tag']==orig[i]['tag']
        if r['layout']=='single':assert r['cpu']==r['end_cpu']==r['worker']==0
        assert r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        by[r['layout'],r['trial'],m].append(r)
    cfg={'single':4,'parallel':6}
    assert list(by)==[(s,t,(j+3*max(t,0))%8) for s,count in cfg.items() for t in range(-1,count) for j in range(8)]
    ref=by['single',-1,0]
    for v in by.values():
        assert len(v)==146 and len({x['wall'] for x in v})==1
        assert all(r['frame']==i and r['packed']==ref[i]['packed'] for i,r in enumerate(v))
    print('packed',sum(r['packed'] for r in ref),'size changes',sum(r['packed']!=orig[i]['packed'] for i,r in enumerate(ref)))
    print('restores',sum(map(len,by.values())),'peak MiB',round(max(r['peak'] for v in by.values() for r in v)/1048576,2))
    for s,count in cfg.items():
        for m in range(8):
            times=[by[s,t,m][0]['wall'] for t in range(count)]
            ratio=[times[t]/by[s,t,0][0]['wall'] for t in range(count)]
            print(s,m,round(median(times),3),round(100*(median(ratio)-1),2),sum(x<1 for x in ratio))
elif id in (1452,1461,1465,1469):
    [x]=rows(id)
    assert x['shortWrites']==8*(301+100+6*9)
    assert x['roundtrips']==x['shortWrites']*5 and x['compressed']>0
    assert x['truncated']==x['compressed']*9 and x['invalid']==x['shortWrites']+x['compressed']*12
    if id in (1461,1465):assert x==next(rows(1452))
    print(x)
elif id in (1453,1454,1456,1460,1466,1470):
    codec={1453:1452,1454:1451}.get(id,id)
    control=1466 if id>=1470 else 1460 if id>=1466 else 1448
    ref659={r['frame']:r for r in rows(1447) if r['codec']==659 and r['layout']=='single' and r['op']=='e' and r['trial']==-1}
    by=defaultdict(list)
    prior={r['frame']:r for r in rows(1451) if r['layout']=='single' and r['trial']==-1 and r['mode']==0}
    if id>=1456:
        prior={r['frame']:r for r in rows(1453) if r['layout']=='single' and r['trial']==-1 and r['mode']==2 and r['op']=='e'}
    for r in rows(id):
        i,m=r['frame'],r['mode']
        assert r['codec']==(659,control,codec)[m]
        assert r['raw']==orig[i]['raw'] and r['tag']==orig[i]['tag']
        if m<2 or (1454<=id<=1466):assert r['packed']==(ref659,orig if control==1448 else prior,prior)[m][i]['packed']
        if r['layout']=='single':assert r['cpu']==r['end_cpu']==r['worker']==0
        assert r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        by[r['layout'],r['trial'],m,r['op']].append(r)
    cfg={'single':3,'parallel':6}
    assert list(by)==[(s,t,(j+max(t,0))%3,op) for s,count in cfg.items() for t in range(-1,count) for j in range(3) for op in 'ed']
    ref=[by['single',-1,m,'e'] for m in range(3)]
    for (s,t,m,op),v in by.items():
        assert len(v)==146 and len({x['wall'] for x in v})==1
        assert all(r['frame']==i and r['packed']==ref[m][i]['packed'] for i,r in enumerate(v))
    print('restores',sum(len(v) for k,v in by.items() if k[-1]=='d'),'peak MiB',round(max(r['peak'] for v in by.values() for r in v)/1048576,2))
    for m,f in enumerate(ref):
        print(m,sum(x['packed'] for x in f),*(sum(x['packed']<y['packed'] for x,y in zip(f,ref[target])) for target in (0,1)))
    for s,count in cfg.items():
        for op in 'ed':
            times=[[by[s,t,m,op][0]['wall'] for t in range(count)] for m in range(3)]
            print(s,op,*(round(median(v),3) for v in times),end=' ')
            for base in times[:2]:
                ratio=[x/y for x,y in zip(times[2],base)]
                print(round(100*(median(ratio)-1),2),sum(x<1 for x in ratio),end=' ')
            print()
elif id in (1455,1459,1464):
    expected={(r['frame'],r['part']):r['literals'] for r in rows(1450) if r['type']==2}
    modes=range(8) if id==1455 else [0,1,3,5,7,8,9,11]
    if id==1464:modes=[11,19,35,51,67,83,99,115]
    costs=[[0.]*(max(modes)+1) for _ in range(3)]
    sizes={}
    for j,r in enumerate(rows(id)):
        key=r['frame'],r['part']
        assert r['raw']==expected[key] and 3<=r['packed']<=r['raw']+3
        assert sizes.setdefault(key,r['packed'])==r['packed']
        t=r['trial']+1
        assert t==(j//8)%3 and r['mode']==modes[(j+sum(key)+3*t)%8] and r['us']>=0
        costs[t][r['mode']]+=r['us']
    assert list(sizes)==list(expected) and j+1==len(expected)*24
    print('blocks, comparisons, input, wire',len(expected),j+1,sum(expected.values()),sum(sizes.values()))
    if id!=1455:assert sizes=={(r['frame'],r['part']):r['packed'] for r in rows(1455) if r['mode']==0 and r['trial']==0}
    for m in modes:print(m,*(round(v[m]/1000,3) for v in costs),round(100*(sum(v[m] for v in costs[1:])/sum(v[modes[0]] for v in costs[1:])-1),2))
elif id in (1457,1462,1473,1476):
    def manifest(path):
        with path.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
    files=manifest(p.parent/f'hold{id}.csv')
    hashes={x['sha256'] for x in files}
    assert len(hashes)==len(files)>0
    for path in p.parent.glob('hold*.csv'):
        if path.stem[4:].isdigit() and int(path.stem[4:])<id:
            assert not hashes.intersection(x.get('sha256') for x in manifest(path))
    data=defaultdict(list)
    for r in rows(id):data[r['file'],r['frame']].append(r)
    assert list(data)==[(i,j) for i,f in enumerate(files) for j in range((int(f['bytes'])+4194303)//4194304)]
    for (i,j),g in data.items():
        assert [(r['trial'],r['mode']) for r in g]==[(t,(m+i+4+j+t+1)%3) for t in range(-1,6) for m in range(3)]
        assert all(r['raw']==min(4194304,int(files[i]['bytes'])-j*4194304) and r['tag']==g[0]['tag'] and min(r['enc'],r['dec'])>0 for r in g)
        if id==1476:
            assert len({r['votes'] for r in g})==1 and 0<=g[0]['votes']<=16
            for m in (0,1):
                assert len({r['packed'] for r in g if (r['mode']==1 or (r['mode']==2 and r['votes']>8))==bool(m)})==1
        else:
            for m in (0,1):assert len({r['packed'] for r in g if bool(r['mode'])==bool(m)})==1
    print('files, frames, restores',len(files),len(data),sum(map(len,data.values())))
    norm=lambda f:Path(f['file']).suffix.lower() if id==1476 else Path(f['file']).suffix
    for ext in sorted({norm(f) for f in files}):
        keys=[i for i,f in enumerate(files) if norm(f)==ext]
        def sizes(m):return [sum(r['packed'] for (i,j),g in data.items() if i==k for r in g if r['mode']==m and r['trial']==0) for k in keys]
        a,b=sizes(0),sizes(1)
        if id==1476:
            c=sizes(2)
            print(ext,len(keys),sum(a),sum(b),sum(c),sum(x>y for x,y in zip(a,c)),sum(x<y for x,y in zip(a,c)))
            print('times',*(round(sum(median(r[k] for r in g if r['trial']>=0 and r['mode']==m) for (i,j),g in data.items() if i in keys)/1000,3) for m in range(3) for k in ('enc','dec')))
        else:print(ext,len(keys),sum(a),sum(b),sum(x>y for x,y in zip(a,b)))
    if id==1476:print('packed',*(sum(r['packed'] for g in data.values() for r in g if r['mode']==m and r['trial']==0) for m in range(3)))
    for m in range(3):
        print(m,*(round(sum(median(r[k] for r in g if r['trial']>=0 and r['mode']==m) for g in data.values())/1000,3) for k in ('enc','dec')))
elif id in (1458,1463):
    previous={(r['frame'],r['mode']//2):r for r in rows(1453) if r['trial']==-1 and r['layout']=='single' and r['op']=='e' and r['mode']!=1}
    measures=list(rows(id))
    assert [(r['frame'],r['trial'],r['mode']) for r in measures]==[(i,t,(i+t+j+1)%2) for i in range(146) for t in range(-1,3) for j in range(2)]
    for r in measures:
        old=previous[r['frame'],r['mode']]
        assert all(r[k]==old[k] for k in ('raw','packed'))
        assert r['enc']>=r['train']+r['write'] and r['dec']>=r['read']
        assert r['write']>=r['scan']+r['tree']+r['emit'] and r['read']>=r['dtable']+r['copy']
        assert bool(r['blocks'])==bool(r['mode']) and r['lit']>=r['symbols'] and r['parts']<=r['blocks']
        if id==1463:
            assert r['opened']<=r['codedInput']<=min(2*r['opened'],r['lit'])
            assert r['codedWire']+r['rawWire']+128*r['mode']<=r['packed']
            assert bool(r['codedWire'])==bool(r['mode'])
            assert r['codedWire']<=r['codedInput']+3*r['parts']
    for m in range(2):
        agg=[]
        for t in range(3):
            counters=Counter()
            for r in measures:
                if r['trial']==t and r['mode']==m:counters.update(r)
            agg.append(counters)
        print(m,{k:round(median(v[k] for v in agg)/1e6,3) for k in list(agg[0])[5:15]})
        print({k:agg[0][k] for k in list(agg[0])[15:]})
        if id==1463 and m:
            a=agg[0]
            for k in list(a)[15:]:
                assert all(v[k]==a[k] for v in agg)
            print('wire, raw, pair hits',a['packed'],a['raw'],a['codedInput']-a['opened'])
            print('coded %, raw %, trailers %',*(round(100*x/a['packed'],5) for x in (a['codedWire'],a['rawWire'],128*146)))
            print('encoder %, decoder %',round(median(100*(v['write']+v['train'])/v['enc'] for v in agg),3),round(median(100*v['read']/v['dec'] for v in agg),3))
elif id in (1468,1471):
    ref={(r['frame'],r['mode']):r['packed'] for r in rows(1466 if id==1468 else 1470) if r['layout']=='single' and r['op']=='e' and r['trial']==-1}
    panel=list(rows(id))
    assert [(r['set'],r['frame']) for r in panel]==[(s,i) for s in range(1,5) for i in range(146)]
    for s in range(1,5):
        sub=[r for r in panel if r['set']==s]
        total=Counter()
        for r in sub:
            assert sum(r[k] for k in ('other','outside','uncoded','coded','commands'))==r['wide']
            assert r['raw']==min(4194304,610000000-4194304*r['frame'])
            assert r['method'] in (139,216 if id==1468 else 217) and r['symbols']<=r['lit']<=2*r['symbols']
            hist=list(r.values())[15:27]
            if id==1471:
                assert r['tables']==r['plain']+r['sparse']+r['dense']
                assert 160*r['plain']<=r['tableBytes']<=160*r['tables']
            assert len(hist)==12 and sum(hist)==320*r['tables']
            assert sum(x*(2048>>j) for j,x in enumerate(hist) if j)==2048*r['tables']
            if s==2:assert (r['base'],r['wide'])==(ref[r['frame'],0],ref[r['frame'],2])
            total.update(r)
        print(s,'base, wide, savings, frames',total['base'],total['wide'],total['base']-total['wide'],sum(r['wide']<r['base'] for r in sub))
        print({k:total[k] for k in list(total)[7:15]})
        print('lengths',list(total.values())[15:27])
        if id==1471:print('tableBytes, plain, sparse, dense',list(total.values())[27:])
elif id in (1472,1475):
    # Optional replay from archived driver stdout. Require the normalized
    # rows and all independent route records to be accounted for in order.
    if len(sys.argv)>2:
        group=0
        stored=p.read_text(encoding='utf-8-sig').splitlines()
        votesOnDisk=(p.parent/'votes1475.csv').read_text(encoding='utf-8-sig').splitlines() if id==1475 else []
        regenerated=[]
        decisions=['set,frame,votes'] if id==1475 else []
        names=['01-easy','02-medium','03-hard','04-random']
        for line in Path(sys.argv[2]).read_text(encoding='utf-8-sig').splitlines():
            if line.startswith('group,'):
                assert line=='group,'+names[group]
                group+=1
            elif line.startswith('layout,'):
                if group==1:regenerated.append('set,'+line)
                assert 'set,'+line==regenerated[0]
            elif line.startswith('vote,'):decisions.append(str(group)+','+line[5:])
            else:regenerated.append(str(group)+','+line)
        assert group==4 and regenerated==stored and votesOnDisk==decisions
    refs={(r['set'],r['frame']):r for r in rows(1471)}
    assert len(refs)==584
    votes={}
    if id==1475:
        for r in rows('votes1475'):
            key=r['set'],r['frame']
            assert key in refs and key not in votes and 0<=r['votes']<=16
            votes[key]=r['votes']
        assert set(votes)=={key for key,r in refs.items() if r['method']==217}
    by=defaultdict(list)
    for r in rows(id):
        s,i,m=r['set'],r['frame'],r['mode']
        ref=refs[s,i]
        assert r['codec']==((659,1470,1472) if id==1472 else (659,1472,1475))[m]
        assert r['raw']==ref['raw'] and r['tag']==ref['tag']
        active=m==1 or (m==2 and (id==1472 or votes.get((s,i),0)>8))
        assert r['packed']==ref['wide' if active else 'base']
        if r['layout']=='single':assert r['worker']==r['cpu']==r['end_cpu']==0
        assert 0<=r['worker']<20 and r['cycles']>0
        assert 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        by[s,r['layout'],r['trial'],m,r['op']].append(r)
    cfg={'single':3,'parallel':6}
    assert list(by)==[(s,l,t,(j+max(t,0))%3,op) for s in range(1,5) for l,count in cfg.items() for t in range(-1,count) for j in range(3) for op in 'ed']
    for v in by.values():
        assert [r['frame'] for r in v]==list(range(146)) and len({x['wall'] for x in v})==1
    print('restores',sum(len(v) for k,v in by.items() if k[-1]=='d'),'peak MiB',round(max(r['peak'] for v in by.values() for r in v)/1048576,2))
    for s in range(1,5):
        print('set, flat, 659, control, trial',s,sum(r['set']==s and r['method']==139 for r in refs.values()),*(sum(r['packed'] for r in by[s,'single',-1,m,'e']) for m in range(3)))
        if votes:print('retained wide',sum(k[0]==s and v>8 for k,v in votes.items()))
        for l,count in cfg.items():
            for op in 'ed':
                times=[[by[s,l,t,m,op][0]['wall'] for t in range(count)] for m in range(3)]
                print(l,op,*(round(median(v),3) for v in times),end=' ')
                for base in times[:2]:
                    ratio=[x/y for x,y in zip(times[2],base)]
                    print(round(100*(median(ratio)-1),2),sum(x<1 for x in ratio),end=' ')
                print()
elif id==1474:
    [x]=rows(id)
    assert x['masks']==131072 and x['entries']==8192
    assert x['plain']+x['sparse']+x['dense']==12000 and min(x.values())>0
    print(x)
else:raise ValueError(id)
