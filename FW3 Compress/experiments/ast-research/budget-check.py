from collections import Counter,defaultdict
from pathlib import Path
from statistics import median
import csv,sys
path=Path(sys.argv[1])
def rows(p):
    with p.open(encoding='utf-8-sig') as f:
        for row in csv.DictReader(f):
            yield {k:v if k in ('set','layout','op') else float(v) if '.' in v else int(v) for k,v in row.items()}
control={(r['set'],r['frame']):r for r in rows(path.parent/'1295.csv') if not r['mode']}
def inventory():
    data=defaultdict(list);total=defaultdict(Counter)
    for r in rows(path):
        k=r['set'],r['frame']
        assert all(r[t]==control[k][t] for t in ('raw','packed','tag'))
        v=data[k]
        assert r['id']==len(v) and r['from']==sum(x['len'] for x in v)
        assert r['copied']+r['lit']==r['len'] and r['kind'] in range(4)
        assert r['map']==(0 if v or r['tag']==151 else (r['raw']+131071)//131072)
        assert r['records']==(9*r['commands'] if r['kind']==3 else 0)
        v.append(r)
        parts=Counter({k:8*r[k] for k in ('frameHead','map','blockHead','rawBytes','sparse','records','literalHead','tree','jumps','payload','cmdHead')})
        parts.update({k:r[k] for k in ('ll','of','ml','llx','ofx','mlx','tail')})
        assert sum(parts.values())==8*r['bytes'] and r['tail']<=8
        parts.update({k:r[k] for k in ('bytes','commands','lit','copied')})
        parts['blocks']+=1
        for name in (r['set'],'all','norm' if r['tag']==243 else 'plain'):
            total[name].update(parts)
    assert len(data)==584 and data.keys()==control.keys()
    for k,v in data.items():
        assert sum(x['len'] for x in v)==control[k]['raw']
        assert sum(x['bytes'] for x in v)==control[k]['packed']
    assert total['all']['bytes']==1493113887
    for name,t in total.items():
        print(name,t['bytes'],t['blocks'],t['commands'])
        print(' '.join(k+'='+str(t[k]/8) for k in t if k not in ('bytes','commands','blocks','copied','lit') and t[k]))
if path.stem=='1296':inventory()
if path.stem=='1297':
    flat={r['frame']:r for r in rows(path.parent/'1296.csv') if r['set']=='03-hard' and r['kind']==3}
    g=defaultdict(Counter);freq=Counter()
    for r in rows(path):
        k=r['frame']
        assert (r['raw'],r['packed'])==(flat[k]['raw'],flat[k]['packed'])
        for t in ('count','match','gap'):g[k][t]+=r[t]
        freq[r['g'],r['m'],r['d'],r['s'],r['p']]+=r['count']
    assert flat.keys()==g.keys()
    for i,c in g.items():
        assert c['match']==flat[i]['copied'] and c['gap']<=flat[i]['sparse'] and c['count']==flat[i]['commands']
    print('verified',len(g),sum(freq.values()))
    for ix in (2,3,4):
        print(ix,sum((k[0]+k[1]+k[ix])*n for k,n in freq.items())/sum(freq.values()))
    for a,b,c in ((11,6,14),(12,6,13),(11,7,13),(12,7,12),(10,6,15),(11,6,13),(6,5,11),(13,7,18),(16,9,22),(15,8,22),(11,5,14)):
        print(a,b,c,sum(n for (i,j,k,s,p),n in freq.items() if i<=a and j<=b and k<=c))
def widths(r):
    g,m,d,p=(r[k] for k in ('g','m','d','p'))
    def fit(a,b,c):return g<=a and m<=b and d<=c
    mid=4 if fit(11,6,13) else 5 if fit(13,7,18) else 9
    return (9,6 if fit(16,9,22) else 9,4 if fit(11,6,14) else 9,
            3 if fit(6,5,11) else mid,2 if not p and g<=7 and m<=7 else mid,
            min(mid,6) if fit(16,8,22) else mid,5 if fit(13,7,19) else 9)
def predictions():
    delta=defaultdict(Counter)
    for r in rows(path.parent/'1297.csv'):
        for i,w in enumerate(widths(r)):delta[r['frame']][i]+=r['count']*(9-w)
    for c in delta.values():
        for i,j in enumerate([2,4,6,0,4,2],7):c[i]=c[j]-3
    return delta
if path.stem in ('1298','1299','1300'):
    pred=predictions()
    times=defaultdict(list)
    for r in rows(path):
        i,m,t=r['frame'],r['mode'],r['trial']
        ref=control[r['set'],i]
        assert r['raw']==ref['raw'] and ref['packed']-r['packed']==pred[i][m]
        assert t==len(times[i,m])-1 and min(r['enc'],r['dec'])>0
        times[i,m].append(r)
    modes={'1298':range(-1,7),'1299':[-1,0,*range(7,13)],'1300':range(-1,13)}[path.stem]
    assert len(times)==len(modes)*124 and len(pred)==124
    for m in modes:
        assert all(len(times[i,m])==6 for i in pred)
        print(m,'saved',sum(c[m] for c in pred.values()),end=' ')
        for k in ('enc','dec'):
            def med(i,mid):return median(x[k] for x in times[i,mid][1:])
            print(k,round(sum(med(i,m) for i in pred)/1000,3),sum(med(i,m)<med(i,-1) for i in pred),end=' ')
        print()
if path.stem=='1301':
    pred=predictions();logs=defaultdict(list)
    codecs=[659,900,904,905,906]
    rounds={'single':5,'parallel':10,'01-easy':0,'02-medium':0,'04-random':0}
    for r in rows(path):
        l,t,op,c=r['layout'],r['trial'],r['op'],r['codec']
        group='03-hard' if rounds[l] else l
        i=r['frame'];ref=control[group,i]
        assert ref['raw']==r['raw'] and ref['tag']==r['tag']
        assert r['packed']==ref['packed']-(pred[i][c-900] if group=='03-hard' else 0)
        assert codecs[r['mode']]==c and r['worker']<(1 if l=='single' else 20)
        bucket=logs[l,t,c,op]
        assert i==len(bucket) and (not bucket or bucket[0]==r['wall']) and r['wall']>0
        bucket.append(r['wall'])
    assert len(logs)==sum(t+1 for t in rounds.values())*len(codecs)*2
    for l,trials in rounds.items():
        for c in codecs:
            if trials:print(l,c,end=' ')
            for op in ('e','d'):
                assert all(len(logs[l,t,c,op])==146 for t in range(-1,trials))
                if not trials:continue
                def seq(id):return [logs[l,t,id,op][0] for t in range(trials)]
                v=seq(c)
                print(op,round(median(v),3),end=' ')
                for ref in (659,900):
                    q=[a/b for a,b in zip(v,seq(ref))]
                    print(round((median(q)-1)*100,2),sum(x<1 for x in q),end=' ')
            if trials:print()
    print('checked',len(logs),'passes')
if path.stem=='1302':
    tests=list(rows(path))
    assert len(tests)==18
    for name,limit,n in [('fields',6,31250),('frames',12,21)]:
        group=[r for r in tests if r['set']==name]
        assert [r['mode'] for r in group]==list(range(1,limit+1))
        assert all(r['good']==n and r['bad']>=12*r['good'] if name=='frames' else r['good']==n and r['bad']>0 for r in group)
        print(name,sum(r['good'] for r in group),sum(r['bad'] for r in group))
if path.stem=='1303':
    with (path.parent/'hold1303.csv').open(encoding='utf-8-sig') as f:files=list(csv.DictReader(f))
    groups=defaultdict(list);parts={}
    for r in rows(path):
        k=r['file'],r['frame']
        assert 0<=k[0]<len(files) and (r['raw'],r['changed'])==parts.setdefault(k,(r['raw'],r['changed']))
        v=groups[k,r['mode']]
        assert r['trial']==len(v)-1 and (not v or v[0]['packed']==r['packed'])
        v.append(r)
    assert len(groups)==3*len(parts) and len(files)==6
    for i,f in enumerate(files):
        keys=[k for k in parts if k[0]==i]
        assert sum(parts[k][0] for k in keys)==int(f['bytes'])
        print(i,len(keys),sum(parts[k][1] for k in keys),sum(groups[k,-1][0]['packed']-groups[k,4][0]['packed'] for k in keys))
    for m in [-1,0,4]:
        assert all(len(groups[k,m])==10 for k in parts)
        print(m,sum(groups[k,m][0]['packed'] for k in parts),
              *(round(sum(median(x[op] for x in groups[k,m][1:]) for k in parts)/1000,3) for op in ['enc','dec']))
if path.stem in ('1304','1305'):
    test=defaultdict(dict)
    modes=range(7) if path.stem=='1304' else [2,*range(7,15)]
    anchor=modes[0]
    for r in rows(path):
        assert r['set']=='02-medium' and r['bytes']>0
        ref=control[r['set'],r['frame']]
        assert all(ref[k]==r[k] for k in ('tag','packed','raw'))
        assert modes[len(test[r['frame']])]==r['mode']
        test[r['frame']][r['mode']]=r
    assert len(test)==146 and all(len(g)==len(modes) for g in test.values())
    if anchor==2:
        for r in rows(path.parent/'1304.csv'):
            if r['mode']==2:assert test[r['frame']][2]==r
    for m in modes:
        values=[g[m] for g in test.values()]
        print(m,sum(r['bytes'] for r in values),sum(r['packed']-r['bytes'] for r in values),
              sum(g[anchor]['bytes']-g[m]['bytes'] for g in test.values()),
              sum(r['bytes']<r['packed'] for r in values),
              *(sum(r['packed']-r['bytes'] for r in values if r['tag']==t) for t in (151,243)))
