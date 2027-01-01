import csv,sys
from pathlib import Path
from statistics import correlation,median
from collections import Counter,defaultdict
from runpy import run_path
path=Path(sys.argv[1])
tests=run_path(str(Path(__file__).with_name('gap-check.py')))
rows=tests['rows']
def audit():
    opportunities=defaultdict(Counter)
    for r in rows(path.parent/'1273.csv'):
        if r['mode']:continue
        v=opportunities[r['frame'],r['block']]
        for key in ('pairs','misses','direct','repeats','usable','bytes'):
            v[key]+=r[key]
    records={}
    timeline=defaultdict(list)
    start=Counter()
    for r in rows(path):
        f,i=r['frame'],r['block']
        old=tests['ref']['02-medium',f]
        assert r['raw']==old['raw'] and old['tag']==243 and old['packed']==r['packed']
        assert i==len(timeline[f]) and 0<r['len']<=131072
        start[f]+=r['len']
        assert r['literals']<=r['len'] and r['commands']==r['rep']+sum(r[f'cnt{j}'] for j in range(6))
        for j in range(6):
            assert max(r[f'sample{j}'],r[f'long{j}'])<=r[f'cnt{j}']
            for p in ('sample','cnt','long'):
                r[f'{p}ge{j}']=sum(r[f'{p}{k}'] for k in range(j,6))
        assert r['samplege0']<=(r['commands']+31)//32
        timeline[f].append((start[f],r))
    assert len(start)==94 and all(v==tests['ref']['02-medium',f]['raw'] for f,v in start.items())
    for f,events in timeline.items():
        assert sum(r['cntge0'] for _,r in events)==sum(x['direct'] for (frame,b),x in opportunities.items() if frame==f)
        for i in range((start[f]+131071)//131072):
            upto=(i+1)*131072
            last=[r for end,r in events if end<=upto][-1]
            features={k:v*131072/last['len'] for k,v in last.items()}
            records[f,i]={**features,**opportunities[f,i]}
    print('internal blocks',sum(map(len,timeline.values())))
    assert set(opportunities)==set(records)
    print('verified',len(start),len(records))
    pairs=[(records[f,i-1],v) for (f,i),v in records.items() if i]
    total=sum(y['bytes'] for x,y in pairs)
    print('pairs',len(pairs),total)
    lengths=[sum(v['bytes'] for (f,i),v in opportunities.items() if i<n) for n in (8,16,32)]
    print('prefix offers',lengths)
    for cutoff in (8,12,16,20,24,26):
        x=[];y=[]
        for f,events in timeline.items():
            if start[f]!=(4<<20):continue
            hist=[r for e,r in events if e<=cutoff*131072][-4:]
            x.append(sum(r['sample5'] for r in hist)/sum(r['len'] for r in hist))
            y.append(sum(opportunities[f,i]['bytes'] for i in range(cutoff,32)))
        print('fixed threshold',cutoff,len(x),round(correlation(x,y),3))
    for key in ('pairs','misses','usable','bytes','commands','literals','rep','direct',
                *(p+'ge'+str(j) for p in ('sample','cnt','long') for j in range(1,6))):
        order=sorted(pairs,key=lambda xy:-xy[0][key])
        print(key,round(correlation([x[key] for x,y in pairs],[y['bytes'] for x,y in pairs]),3),
              *(str(round(order[n][0][key],1))+'/'+str(round(100*sum(y['bytes'] for x,y in order[:n])/total,2))
                for n in (290,580,1450)))
if path.stem=='1279':audit()
if path.stem=='1280':tests['screen'](800,12)
if path.stem=='1282':tests['screen'](812,12)
if path.stem in ('1284','1285','1286'):
    tests['edges']({'1284':800,'1285':814,'1286':816}[path.stem])
if path.stem=='1287':
    a,b=rows(path)
    assert a.pop('avx')==0 and b.pop('avx')==1 and a==b
    assert a['expanded']==200 and a['checks']>=200*131072 and a['samples']>120*31
    print('verified',a)
if path.stem=='1281':
    a,b=rows(path)
    assert a.pop('avx')==0 and b.pop('avx')==1 and a==b
    assert a['expanded']==80 and a['checks']>=80*131072 and a['samples']>60*31
    print('verified',a)
if path.stem=='1283':
    ids=(659,654,800,814,816)
    screen={(r['mode'],r['frame']):r['packed'] for i in (1280,1282)
            for r in rows(path.parent/(str(i)+'.csv'))}
    g=defaultdict(list)
    rounds={'parallel':10,'single':5}
    for r in rows(path):
        name=r['layout']
        assert r['codec']==ids[r['mode']]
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
            control=tests['ref']['02-medium',i]
            assert r['tag']==control['tag'] and r['raw']==control['raw']
            if m<2 or r['tag']!=243:assert r['packed']==control['packed']
            if (ids[m],i) in screen:assert r['packed']==screen[ids[m],i]
    print('verified',len(g)*73,'peak MiB',round(max(v[0]['peak'] for v in g.values())/2**20,2))
    for name,n in rounds.items():
        for m in range(5):
            frames=g[name,-1,m,'e']
            print(name,frames[0]['codec'],sum(r['packed'] for r in frames),sum(r['packed']<tests['ref']['02-medium',r['frame']]['packed'] for r in frames),end=' ')
            for op in 'ed':
                times=[g[name,t,m,op][0]['wall'] for t in range(n)]
                print(op,round(median(times),3),sum(v<g[name,t,0,op][0]['wall'] for t,v in enumerate(times)),end=' ')
            print()
    for m in (2,3,4):
        base=g['single',-1,0,'e']
        alt=g['single',-1,m,'e']
        delta=[a['packed']-b['packed'] for a,b in zip(base,alt) if a['tag']==243]
        print('normalized',ids[m],len(delta),sum(v<0 for v in delta),median(delta),min(delta),max(delta))
        for name,n in rounds.items():
            for tag in (151,243):
                def cost(z):
                    return sum(median(g[name,t,z,'e'][i]['cycles'] for t in range(n))
                               for i,r in enumerate(base) if r['tag']==tag)
                print(name,tag,'cycle delta %',round(100*(cost(m)/cost(0)-1),2))
