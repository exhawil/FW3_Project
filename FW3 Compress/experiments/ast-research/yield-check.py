from pathlib import Path
from collections import defaultdict,Counter
from statistics import median
import sys,csv
p=Path(sys.argv[1])
exp=int(p.stem)
def rows(name):
    with (p.parent/f'{name}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k in ('layout','op') else float(v) if '.' in v else int(v) for k,v in r.items()}
baseline={(r['set'],r['frame']):r for r in rows(1471)}
assert len(baseline)==584
if exp==1477:
    frames=defaultdict(list)
    for r in rows(exp):
        key=r['set'],r['frame']
        assert r['raw']==baseline[key]['raw'] and r['block']==len(frames[key])
        assert r['bkind']<3 and r['wkind']<3 and min(r.values())>=0
        if r['wkind']==2:
            assert r['lit']<=131072 and r['pairs']*2<=r['lit']
            assert r['ascii']+r['zero']<=r['lit'] and r['distinct']<=256
            assert r['nh']<=min(r['ascii'],256)
        if r['bkind']==r['wkind']==2:
            assert r['equal'] and r['base']-r['wide']==r['refbytes']-r['wire']-128*(r['block']==0)
        frames[key].append(r)
    assert list(frames)==[(s,i) for s in [1,2] for i in range(146)]
    for k,v in frames.items():
        for x in ['base','wide']:assert sum(r[x] for r in v)==baseline[k][x]
    for s in [1,2]:
        group=[r for k,v in frames.items() if k[0]==s for r in v]
        print(s,'blocks',len(group),'kind differences',sum(r['bkind']!=r['wkind'] for r in group))
        for low in [0,1024,2048,4096,8192,16384]:
            sub=[r for r in group if r['lit']>=low]
            print(low,len(sub),sum(r['base']-r['wide']+128*(r['block']==0) for r in sub),sum(r['base']+128*(r['block']==0)>r['wide'] for r in sub))
elif exp in (1478,1480,1481):
    by=defaultdict(list)
    v=list(rows(exp))
    assert [(r['set'],r['frame'],r['mode']) for r in v]==[(s,i,(i+j)%9) for s in [1,2] for i in range(146) for j in range(9)]
    for r in v:
        b=baseline[r['set'],r['frame']]
        assert r['raw']==b['raw'] and min(r['enc'],r['dec'])>0
        if r['mode']==8:assert r['method']==217 and r['packed']==b['wide']
        elif r['method']==175:assert r['packed']==b['base']
        else:assert r['method']==218
        by[r['set'],r['mode']].append(r)
    for (s,m),group in sorted(by.items()):
        print(s,m,sum(r['packed'] for r in group),sum(r['method']==175 for r in group),*(round(sum(r[k] for r in group)/1000,3) for k in ['enc','dec']))
    if exp==1481:
        full=[r['packed'] for r in rows(1480) if r['mode']==2]
        assert full==[r['packed'] for r in v if r['mode']==0]
elif exp==1482:
    [x]=rows(exp)
    assert x==next(rows(1469))
    print(x)
elif exp==1479:
    expected=defaultdict(list)
    for r in rows(1477):
        if r['wkind']==2 and r['lit']>=2048:expected[r['set'],r['frame']].append(r)
    groups=defaultdict(list)
    data=list(rows(exp))
    assert [(r['set'],r['frame'],r['mode']) for r in data]==[(s,i,(i+j)%18) for s,i in expected for j in range(18)]
    for r in data:
        k=r['set'],r['frame'];v=expected[k]
        assert len(v)==r['parts'] and r['total']==sum(x['lit'] for x in v)
        assert r['source']>0 and r['train']>0 and r['encode']>0
        if r['mode']==0:assert r['bytes']==128+sum(x['wire'] for x in v)
        if 12<=r['mode']<=14:assert r['source']==r['total']
        groups[k[0],r['mode']].append(r)
    print('parts checked',sum(x['parts'] for x in data))
    for (s,m),v in sorted(groups.items()):
        base=groups[s,0]
        print(s,m,sum(r['bytes']-u['bytes'] for r,u in zip(v,base)),sum(r['bytes']<u['bytes'] for r,u in zip(v,base)),*(round(sum(r[k] for r in v)/1000,2) for k in ['train','encode']))
elif exp in (1483,1489):
    prior={(r['set'],r['frame'],r['mode']):r for r in rows(1475) if r['trial']==-1 and r['layout']=='single' and r['op']=='e' and r['mode']!=1}
    screen={(r['set'],r['frame']):r for r in rows(1481) if r['mode']==7}
    assert len(prior)==1168 and len(screen)==292
    if len(sys.argv)>2:
        group=0
        rebuilt=[]
        for line in Path(sys.argv[2]).read_text(encoding='utf-8-sig').splitlines():
            if line.startswith('group,'):
                assert line=='group,'+['01-easy','02-medium','03-hard','04-random'][group]
                group+=1
            elif line.startswith('layout,'):
                if group==1:rebuilt.append('set,'+line)
                assert 'set,'+line==rebuilt[0]
            else:rebuilt.append(str(group)+','+line)
        assert group==4 and rebuilt==p.read_text(encoding='utf-8-sig').splitlines()
    by=defaultdict(list)
    for r in rows(exp):
        s,i,m=r['set'],r['frame'],r['mode']
        b=prior[s,i,2 if m else 0]
        assert r['codec']==((659,1475,1483) if exp==1483 else (659,1483,1489))[m]
        assert r['raw']==b['raw'] and r['tag']==b['tag']
        assert r['packed']==(screen[s,i]['packed'] if (m==2 or (m==1 and exp==1489)) and s<=2 else b['packed'])
        if r['layout']=='single':assert r['worker']==r['cpu']==r['end_cpu']==0
        assert 0<=r['worker']<20 and r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        by[s,r['layout'],r['trial'],m,r['op']].append(r)
    cfg={'single':3,'parallel':6}
    assert list(by)==[(s,l,t,(j+max(t,0))%3,op) for s in range(1,5) for l,count in cfg.items() for t in range(-1,count) for j in range(3) for op in 'ed']
    for v in by.values():
        assert [r['frame'] for r in v]==list(range(146)) and len({x['wall'] for x in v})==1
    print('restores',sum(len(v) for k,v in by.items() if k[-1]=='d'),'peak MiB',round(max(r['peak'] for v in by.values() for r in v)/1048576,2))
    for s in range(1,5):
        parts=[by[s,'single',-1,m,'e'] for m in range(3)]
        print('set, 659, control, trial',s,*(sum(r['packed'] for r in v) for v in parts),'wins',*(sum(x['packed']<y['packed'] for x,y in zip(parts[2],v)) for v in parts[:2]))
        for l,count in cfg.items():
            for op in 'ed':
                times=[[by[s,l,t,m,op][0]['wall'] for t in range(count)] for m in range(3)]
                print(l,op,*(round(median(v),3) for v in times),end=' ')
                for base in times[:2]:
                    ratio=[x/y for x,y in zip(times[2],base)]
                    print(round(100*(median(ratio)-1),2),sum(x<1 for x in ratio),end=' ')
                print()
elif exp in (1484,1492):
    def manifest(path):
        with path.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
    files=manifest(p.parent/'hold1484.csv')
    hashes={x['sha256'] for x in files}
    assert len(hashes)==len(files)>0
    for path in p.parent.glob('hold*.csv'):
        # 1492 deliberately replays 1484. Check exclusions as of selection.
        if path.stem[4:].isdigit() and int(path.stem[4:])<1484:
            assert not hashes.intersection(x.get('sha256') for x in manifest(path))
    data=defaultdict(list)
    for r in rows(exp):data[r['file'],r['frame']].append(r)
    assert list(data)==[(i,j) for i,f in enumerate(files) for j in range((int(f['bytes'])+4194303)//4194304)]
    for (i,j),g in data.items():
        assert [(r['trial'],r['mode']) for r in g]==[(t,(m+i+4+j+t+1)%3) for t in range(-1,6) for m in range(3)]
        assert all(r['raw']==min(4194304,int(files[i]['bytes'])-j*4194304) and r['tag']==g[0]['tag'] and min(r['enc'],r['dec'])>0 for r in g)
        if exp==1484:assert len({r['votes'] for r in g})==1 and 0<=g[0]['votes']<=16
        for m in range(3):assert len({r['packed'] for r in g if r['mode']==m})==1
        if exp==1484 and g[0]['votes']<=8:assert len({r['packed'] for r in g})==1
    if exp==1492:
        ref={(r['file'],r['frame'],r['mode']):r['packed'] for r in rows(1484) if r['trial']==0}
        for k,g in data.items():
            for r in g:assert r['packed']==ref[k+(2 if r['mode'] else 0,)]
    print('files, frames, restores, bytes',len(files),len(data),sum(map(len,data.values())),sum(int(x['bytes']) for x in files))
    suffix=lambda f:Path(f['file']).suffix.lower()
    for ext in sorted({suffix(f) for f in files})+['all']:
        keys=[i for i,f in enumerate(files) if ext=='all' or suffix(f)==ext]
        def sizes(m):return [sum(r['packed'] for (i,j),g in data.items() if i==k for r in g if r['mode']==m and r['trial']==0) for k in keys]
        a,b,c=map(sizes,range(3))
        print(ext,len(keys),sum(a),sum(b),sum(c),*(sum(x>y for x,y in zip(v,c)) for v in (a,b)),*(sum(x<y for x,y in zip(v,c)) for v in (a,b)))
        print('times',*(round(sum(median(r[k] for r in g if r['trial']>=0 and r['mode']==m) for (i,j),g in data.items() if i in keys)/1000,3) for m in range(3) for k in ('enc','dec')))
elif exp in (1485,1490):
    a=list(rows(exp))
    if exp==1490:assert a==list(rows(1485))
    sizes=[4095,4096,4097,8192,16384,32768,65536,131071,131072,131073,262143,262144,262145,524288,1048575,2097152,4194303,4194304]
    assert [(r['family'],r['raw']) for r in a]==[(j,n) for j in range(8) for n in sizes]
    for r in a:
        assert (r['method']==1 if r['raw']<4096 else r['method'] in (139,175,218))
        assert r['invalid']==(4 if r['method']==218 else 2)
        assert r['rawWide']<=r['wide'] and r['mixed']==int(bool(r['standard'] and r['wide']))
    assert any(r['mixed'] for r in a)
    print(len(a),Counter(r['method'] for r in a),*(sum(r[k] for r in a) for k in ('standard','wide','rawWide','mixed','invalid')))
elif exp==1486:
    data=list(rows(exp))
    assert [(r['set'],r['frame'],r['trial'],r['mode']) for r in data]==[(s,i,t,(i+t+1+(3-j if t>=4 else j))%4) for s in (3,4) for i in range(146) for t in range(-1,8) for j in range(4)]
    groups=defaultdict(list)
    for r in data:
        s,i=r['set'],r['frame']
        ref=baseline[s,i]
        assert r['raw']==ref['raw'] and r['packed']==ref['base'] and r['us']>0
        assert r['method']==(139 if ref['method']==139 else 175)
        if r['trial']>=0:groups[s,r['method'],r['trial'],r['mode']].append(r)
    print('restores',len(data),'minimum cycles',min(r['cycles'] for r in data))
    for s,k in ((3,139),(3,175),(4,139)):
        g=groups[s,k,0,0]
        print(s,k,len(g),'votes over 8',sum(r['votes']>8 for r in g))
        for field in ('us','cycles'):
            totals=[[sum(r[field] for r in groups[s,k,t,m]) for t in range(8)] for m in range(4)]
            print(field,*(round(median(v)/(1e3 if field=='us' else 1e6),3) for v in totals))
            for x,y in ((1,0),(3,2),(2,0),(3,1)):
                change=[100*(a/b-1) for a,b in zip(totals[x],totals[y])]
                print(x,y,round(median(change),2),sum(v>0 for v in change))
elif exp==1487:
    v=list(rows(exp))
    assert [(r['frame'],r['trial'],r['mode']) for r in v]==[(i,t,(t+i+j+1)%2) for i in range(146) for t in range(-1,3) for j in range(2)]
    ref={(r['frame'],r['mode']//2):r for r in rows(1483) if r['set']==2 and r['layout']=='single' and r['trial']==-1 and r['op']=='e' and r['mode']!=1}
    for r in v:
        old=ref[r['frame'],r['mode']]
        assert (r['raw'],r['packed'])==(old['raw'],old['packed'])
        assert r['enc']>=r['stage']+r['compact'] and r['dec']>=r['read']
        assert r['compact']>=r['train']+r['scan']+r['tree']+r['emit']
        assert r['read']>=r['dtable']+r['copy']
        assert r['opened']<=r['codedInput']<=r['lit'] and r['lit']>=r['symbols']
        assert r['packed']>=r['codedWire']+r['rawWire']+128*r['mode']
    for m in range(2):
        totals=[]
        for t in range(3):
            total=Counter()
            for r in v:
                if r['trial']==t and r['mode']==m:total.update(r)
            totals.append(total)
        print(m,{k:round(median(x[k] for x in totals)/1e6,3) for k in list(totals[0])[5:16]})
        for k in list(totals[0])[16:]:assert len({x[k] for x in totals})==1
        print({k:totals[0][k] for k in list(totals[0])[16:]})
elif exp in (1488,1491):
    data=list(rows(exp))
    ids=[659,1475,1483] if exp==1488 else [1489]
    assert [(r['workers'],r['id']) for r in data]==[(n,i) for n in [1,20] for i in ids]
    expected=Counter()
    for r in rows(1483):
        if r['set']==2 and r['trial']==-1 and r['layout']=='single' and r['op']=='e':expected[r['codec']]+=r['packed']
    for r in data:
        assert r['packed']==expected[min(1483,r['id'])] and r['frames']==146
        assert r['peak']>=r['prePeak']>=r['ws'] and r['maxCharge']>=r['preCharge']>=r['commit']
        print(r['workers'],r['id'],*(round(x/1048576,3) for x in [r['peak'],r['peak']-r['prePeak'],r['maxCharge'],r['maxCharge']-r['preCharge']]))
else:raise ValueError(exp)
