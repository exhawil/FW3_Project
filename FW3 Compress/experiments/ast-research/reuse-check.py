from collections import Counter,defaultdict
from pathlib import Path
from statistics import median
import csv,sys
path=Path(sys.argv[1])
def rows(p):
    with p.open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k in ('set','layout','op') else float(v) if '.' in v else int(v) for k,v in r.items()}
ref={r['frame']:r for r in rows(path.parent/'1271.csv') if r['set']=='02-medium' and r['tag']==243}
def audit():
    data={}
    for r in rows(path):
        k=r['frame'],r['block'],r['mode'],r['group']
        assert k not in data
        assert r['raw']==ref[k[0]]['raw'] and r['packed']==ref[k[0]]['packed']
        assert 0<=k[1]<32 and 0<=k[2]<4 and 0<=k[3]<5
        assert r['pairs']==r['misses']+r['repeats']+r['direct']
        assert r['lost']+r['retained']==r['direct'] and r['usable']<=r['gained']
        data[k]=r
    assert {k[0] for k in data}==set(ref) and len(ref)==94
    blocks={(f,b) for f,b,m,g in data}
    total=defaultdict(Counter)
    for f,b in blocks:
        for m in range(4):
            top=data[f,b,m,0]
            assert all(top[k]==data[f,b,0,0][k] for k in ['pairs','misses','repeats','direct'])
            assert top['gained']==sum(data.get((f,b,m,g),{}).get('gained',0) for g in range(1,5))
            if m!=3:assert not top['lost']
            for k in ['pairs','misses','repeats','direct','lost','gained']:total[m][k]+=top[k]
            for g in range(1,5):
                v=data.get((f,b,m,g),{})
                for k in ['gained','usable','bytes']:total[m,g][k]+=v.get(k,0)
    assert total[0]['pairs']==54920417 and total[0]['misses']==35229011
    print('verified',len(ref),len(blocks))
    for m in range(4):
        print('mode',m,dict(total[m]),'usable',sum(total[m,g]['usable'] for g in range(1,5)))
        for g in range(1,5):print(g,*total[m,g].values())
if path.stem=='1273':audit()
if path.stem!='1273':
    from runpy import run_path
    tests=run_path(str(Path(__file__).with_name('gap-check.py')))
    if path.stem=='1274':tests['screen'](763,12)
    if path.stem=='1276':tests['screen'](787,12)
    if path.stem=='1278':tests['edges'](781)
    if path.stem=='1275':
        tests['screen'](775,12)
        lens={(r['frame'],r['mode']):r['packed'] for r in rows(path)}
        for f,m in lens:
            if m>=775:assert lens[f,m]==lens[f,775+3*((m-775)//3)]
            if 775<=m<=777:assert lens[f,m]==lens[f,659]
if path.stem=='1277':
    ids=(659,654,781,788,794)
    screen={(r['mode'],r['frame']):r['packed'] for i in (1275,1276)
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
    # Concentration of observed size gains. The ordering is retrospective,
    # not available to a practical encoder. No proxy is used to change the run.
    for m in (2,3,4):
        base=g['single',-1,0,'e']
        newer=g['single',-1,m,'e']
        delta={i:x['packed']-newer[i]['packed'] for i,x in enumerate(base) if x['tag']==243}
        best=sorted(delta.values(),reverse=True)
        assert len(delta)==94
        print('distribution',ids[m],sum(x>0 for x in best),sum(x<0 for x in best),
              'median B',median(best),'top 10 share',round(100*sum(best[:10])/sum(best),1))
        for name,n in rounds.items():
            def cost(mode,i):
                return median(g[name,t,mode,'e'][i]['cycles'] for t in range(n))
            for tag in (243,151):
                group=[i for i,r in enumerate(base) if r['tag']==tag]
                a,b=(sum(cost(mode,i) for i in group) for mode in (0,m))
                print(name,ids[m],tag,'cycle delta %',round(100*(b/a-1),2))
    from statistics import correlation
    proxies=[Counter() for _ in range(6)]
    for r in rows(path.parent/'1273.csv'):
        if r['mode'] or not r['group']:continue
        b=r['block']
        for ix,use in enumerate((b==0,b<2,b<4,b%8==0,b%4==0,True)):
            if use:proxies[ix][r['frame']]+=r['bytes']
    a,b=(g['single',-1,m,'e'] for m in (0,2))
    save={i:r['packed']-b[i]['packed'] for i,r in enumerate(a) if r['tag']==243}
    for proxy in proxies:
        best=sorted(save,key=lambda i:proxy[i],reverse=True)
        print('proxy',round(correlation(list(save.values()),[proxy[i] for i in save]),3),
              sum(save[i] for i in best[:10]),sum(save[i] for i in best[:24]))
