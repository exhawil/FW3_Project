from pathlib import Path
from statistics import median
from collections import defaultdict
import csv,sys
path=Path(sys.argv[1])
def rows(p):
    with p.open() as f:
        for r in csv.DictReader(f):
            yield {k:v if k in ('layout','op','group') else float(v) if '.' in v else int(v) for k,v in r.items()}
ref={(r['frame'],r['codec']):r for r in rows(path.parent/'1224.csv')
    if r['layout']=='single' and r['trial']==-1 and r['op']=='e'}
def meter():
    g=defaultdict(list)
    for r in rows(path):
        k=r['frame'],r['codec']
        assert all(r[j]==ref[k][j] for j in ('raw','packed','tag'))
        assert r['empty']<=r['ll8']<=r['seq'] and r['ml6']<=r['ml8']<=r['ml16']<=r['seq']
        assert r['literal']+r['match']<=r['raw'] and r['off8']<=r['off16']<=r['seq']
        g[k].append(r)
    assert set(g)==set(ref)
    for v in g.values():
        assert [r['trial'] for r in v]==list(range(-1,4))
        for k in list(v[0])[9:]:assert len(set(r[k] for r in v))==1
    for tag in (151,243):
        for codec in (573,654):
            tt=[v[1:] for (i,c),v in g.items() if c==codec and v[0]['tag']==tag]
            print(tag,codec,len(tt))
            for field in list(tt[0][0])[6:]:
                n=sum(median(x[field] for x in v) for v in tt)
                print(field,round(n/1000,3) if field in ('wall','read','copy') else int(n),end=' ')
            print()
if path.stem=='1229':meter()
def screen():
    g=defaultdict(list)
    for r in rows(path):
        k=r['frame'],r['codec']
        assert r['codec']==654 and all(r[j]==ref[k][j] for j in ('raw','packed','tag'))
        g[k[0]].append(r)
    assert list(g)==list(range(0,146,5))
    times={}
    for i,v in g.items():
        assert [(r['trial'],r['mode']) for r in v]==[(t,(i//5+3*(t+1)+j)%10) for t in range(-1,6) for j in range(10)]
        for m in range(10):
            times[i,m]=median(r['wall'] for r in v if r['trial']>=0 and r['mode']==m)
    print('verified',sum(map(len,g.values())))
    for tag in (151,243,0):
        ids=[i for i in g if not tag or ref[i,654]['tag']==tag]
        print(tag,len(ids),'mode sum_ms delta% wins vs archived / rebuilt')
        for m in range(10):
            total=sum(times[i,m] for i in ids)
            if m==0:base=total
            print(m,round(total/1000,3),round(100*(total/base-1),2),*(sum(times[i,m]<times[i,j] for i in ids) for j in (0,1)))
if path.stem in ('1230','1231'):screen()
def full(held,id,baseline=654):
    if held:
        with (path.parent/('hold'+path.stem+'.csv')).open(encoding='utf-8-sig') as f:files=list(csv.DictReader(f))
        assert len({r['sha256'] for r in files})==len(files)
        n=sum(int(r['bytes']) for r in files)
        print(len(files),'files',n,'bytes')
        layouts={'held20':(6,8),'held1':(2,6)}
    else:
        n=610000000
        layouts={'01-easy':(0,6),'parallel':(8,8),'single':(4,6),'03-hard':(0,6),'04-random':(0,6)}
    original={(r['layout'],r['frame']):r for r in rows(path.parent/'1224.csv')
        if r['trial']==-1 and r['op']=='e' and r['codec']==654}
    g=defaultdict(list)
    for r in rows(path):
        name=r['layout']
        assert r['codec']==(baseline,id)[r['mode']]
        if name in ('single','held1'):assert r['worker']==r['cpu']==r['end_cpu']==0
        assert 0<=r['plan']<=r['start']<=r['stop']<=r['wall'] and r['cycles']>0
        g[name,r['trial'],r['mode'],r['op']].append(r)
    assert list(g)==[(name,t,(j+t+1)%2,op) for name,(enc,extra) in layouts.items()
         for t in range(-1,enc+extra) for j in range(2) for op in ('ed' if t<enc else 'd')]
    for (name,t,m,op),group in g.items():
        assert len(group)==(n+4194303)//4194304 and len({r['wall'] for r in group})==1
        assert sum(r['raw'] for r in group)==n
        for i,r in enumerate(group):
            ctrl=g['held20',-1,0,'e'][i] if held else original[name,i]
            assert r['frame']==i and all(r[k]==ctrl[k] for k in ('packed','tag','raw'))
    print('verified decodes',sum(len(rs) for (*_,op),rs in g.items() if op=='d'),
          'peak MiB',round(max(v[0]['peak'] for v in g.values())/2**20,2))
    for name,(enc,extra) in layouts.items():
        data=g[name,-1,0,'e']
        print(name,sum(r['packed'] for r in data),sum(r['tag']==243 for r in data),'normalized')
        for op,begin,end in dict.fromkeys([('e',0,enc),('d',0,enc+extra),('d',enc,enc+extra)]):
            if begin==end:continue
            a,b=([g[name,t,m,op][0]['wall'] for t in range(begin,end)] for m in (0,1))
            print(op,begin,end,*(round(median(v),3) for v in (a,b)),round(100*(median(b)/median(a)-1),2),sum(x<y for x,y in zip(b,a)))
if path.stem in ('1232','1233'):full(path.stem=='1233',658)
if path.stem=='1235':full(False,659)
def edges():
    data=list(rows(path))
    expected=[(n+shift,p,m) for n in (4096,32768,65536,131072,262144,1048576,4194304)
              for shift in (-17,-8,-1,0,1,8,17) if n+shift<=4194304
              for p in range(5) for m in (573,654)]
    assert [(r['raw'],r['pattern'],r['codec']) for r in data]==expected
    assert {r['tag'] for r in data}=={151,243}
    print('checked',len(data),'normalized',sum(x['tag']==243 for x in data))
if path.stem in ('1234','1236'):edges()
if path.stem=='1238':full(True,659)
def trio():
    g=defaultdict(list)
    cycle=['012','120','201','021','210','102']
    rounds={'parallel':12,'single':6}
    for r in rows(path):
        name,t,m,op=r['layout'],r['trial'],r['mode'],r['op']
        assert r['codec']==(573,654,659)[m] and r['cycles']>0
        if name=='single':assert r['worker']==r['cpu']==r['end_cpu']==0
        assert 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        orig=ref[r['frame'],654 if m else 573]
        assert all(r[k]==orig[k] for k in ('raw','packed','tag'))
        g[name,t,m,op].append(r)
    assert list(g)==[(name,t,int(m),op) for name,n in rounds.items() for t in range(-1,n)
         for m in ('012' if t<0 else cycle[min(t,11-t)]) for op in 'ed']
    for v in g.values():
        assert len({r['wall'] for r in v})==1 and [r['frame'] for r in v]==list(range(146))
    print('verified',len(g)*73,'peak MiB',round(max(v[0]['peak'] for v in g.values())/2**20,2))
    for name,n in rounds.items():
        for op in 'ed':
            x=[[g[name,t,m,op][0]['wall'] for t in range(n)] for m in range(3)]
            print(name,op,'ms',*(round(median(v),3) for v in x))
            for m in range(2):
                print('vs',573 if not m else 654,round(100*(median(x[2])/median(x[m])-1),2),
                     sum(a<b for a,b in zip(x[2],x[m])),'/',n)
if path.stem=='1237':trio()
