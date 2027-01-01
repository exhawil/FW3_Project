from pathlib import Path
import sys,csv
from collections import Counter,defaultdict
from statistics import median
path=Path(sys.argv[1])
def rows(p):
    with p.open(encoding='utf-8-sig') as f:
        for row in csv.DictReader(f):
            yield {k:v if k in ('set','layout','op') else float(v) if '.' in v else int(v) for k,v in row.items()}
reference={('02-medium' if r['layout']=='single' else r['layout'],r['frame']):r
    for r in rows(path.parent/'1244.csv') if r['layout']!='parallel' and r['trial']==-1 and r['op']=='e' and r['codec']==659}
def screen(lo,hi):
    grouped=defaultdict(dict)
    modes=[0]+list(range(lo,hi+1))
    for r in rows(path):
        k=r['set'],r['frame']
        assert all(reference[k][t]==r[t] for t in ('raw','tag'))
        assert r['mode'] not in grouped[k] and r['packed']>10
        grouped[k][r['mode']]=r['packed']
    assert list(grouped)==[(s,i) for s in ('01-easy','02-medium') for i in range(0,146,11)]
    assert all(list(v)==modes and v[0]==reference[k]['packed'] for k,v in grouped.items())
    print('checked',len(grouped)*len(modes),'frames across',len(modes),'modes')
    for name in ('01-easy','02-medium','all',243):
        data=[v for k,v in grouped.items() if name=='all' or name==k[0] or name==reference[k]['tag']]
        def costs(m):
            return sum(v[m]-v[0] for v in data),m,sum(v[m]<v[0] for v in data)
        print(name,len(data),sum(v[0] for v in data),sorted(map(costs,modes[1:]))[:6])
if path.stem=='1288':screen(1,48)
if path.stem=='1289':screen(49,78)
if path.stem=='1292':screen(79,120)
if path.stem in ('1290','1293'):
    a=list(rows(path))
    expected=[(n+z,k,m) for n in (64,4096,32768,65536,131072,262144,1048576,4194304)
              for z in (-17,-8,-1,0,1,8,17) if n+z<=4194304 for k in range(7) for m in ((9,74) if path.stem=='1290' else (97,116))]
    assert [(x['raw'],x['pattern'],x['mode']) for x in a]==expected
    assert all(x['packed']>11 and x['tag'] in (151,243) for x in a)
    print('verified',len(a),Counter(x['tag'] for x in a))
if path.stem in ('1291','1294'):
    counts={'easy1':3,'01-easy':6,'medium1':3,'02-medium':6,'03-hard':0,'04-random':0}
    modes=(659,9,74) if path.stem=='1291' else (659,97,116)
    old={(r['set'],r['frame'],r['mode']):r['packed'] for f in (('1288','1289') if path.stem=='1291' else ('1292',))
         for r in rows(path.parent/(f+'.csv')) if r['mode'] in modes}
    g=defaultdict(list)
    for r in rows(path):
        name,t,m=r['layout'],r['trial'],r['mode']
        assert r['codec']==modes[m] and r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        if name.endswith('1'):assert r['worker']==r['cpu']==r['end_cpu']==0
        g[name,t,m,r['op']].append(r)
    assert list(g)==[(name,t,(j if t<0 else ((2-j if (t//3)%2 else j)+t%3)%3),op)
        for name,n in counts.items() for t in range(-1,n) for j in range(3) for op in 'ed']
    for (name,t,m,op),group in g.items():
        label={'easy1':'01-easy','medium1':'02-medium'}.get(name,name)
        assert len(group)==146 and sum(r['raw'] for r in group)==610000000
        assert len({r['wall'] for r in group})==1
        for i,r in enumerate(group):
            control=reference[label,i]
            assert r['frame']==i and r['raw']==control['raw'] and r['packed']==g[label,-1,m,'e'][i]['packed']
            if m:
                assert r['tag']==modes[m]
                key=label,i,modes[m]
                if key in old:assert r['packed']==old[key]
            else:assert (r['tag'],r['packed'])==(control['tag'],control['packed'])
    print('verified',len(g)*73,'peak MiB',round(max(v[0]['peak'] for v in g.values())/2**20,1))
    totals=[0]*3
    for name,n in counts.items():
        for m in range(3):
            frames=g[name,-1,m,'e']
            size=sum(x['packed'] for x in frames)
            if not name.endswith('1'):totals[m]+=size
            oldframes=g[name,-1,0,'e']
            print(name,modes[m],size,size-sum(r['packed'] for r in oldframes),
                  sum(x['packed']<y['packed'] for x,y in zip(frames,oldframes)),end=' ')
            if n:
                for op in 'ed':
                    a,b=([g[name,t,j,op][0]['wall'] for t in range(n)] for j in (0,m))
                    print(op,round(median(b),3),round(100*(median(b)/median(a)-1),2),sum(x<y for x,y in zip(b,a)),end=' ')
            print()
    print('total',totals)
if path.stem=='1295':
    data=list(rows(path))
    expected={(r['layout'],r['frame'],r['codec']):r['packed'] for r in rows(path.parent/'1294.csv')
              if r['trial']==-1 and r['op']=='e' and r['layout'][0]=='0'}
    assert [(x['set'],x['frame'],x['mode']) for x in data]==[
        (s,i,m) for s in ('01-easy','02-medium','03-hard','04-random') for i in range(146) for m in (0,97,121,116,122)]
    total=defaultdict(Counter)
    for r in data:
        s,f,m=r['set'],r['frame'],r['mode']
        assert all(r[t]==reference[s,f][t] for t in ('tag','raw'))
        if m<121:assert r['packed']==expected[s,f,m or 659]
        for name in (s,'all'):total[name][m]+=r['packed']
    print('verified',len(data),'streams')
    for name,v in total.items():
        for m,key in ((97,121),(116,122)):
            costs=(v[key]-v[0],v[m]-v[key],v[m]-v[0])
            assert sum(costs[:2])==costs[2]
            print(name,m,*costs)
