from pathlib import Path
from statistics import median
import runpy,sys,csv
path=Path(sys.argv[1])
id=int(path.stem)
if id==1798:
    with path.open(encoding='ascii') as f:
        result=list(csv.DictReader(f))
    assert len(result)==1 and list(map(int,result[0].values()))==[1755,6656,4004,242302,640]
    print(result)
    sys.exit()
def layouts():
    if id in (1797,1799):
        panel=load('hold1797')
        assert len(panel)==len({r['sha256'] for r in panel})
        seen={r['sha256'] for p in path.parent.glob('hold*.csv') if p.stem[4:].isdigit() and int(p.stem[4:])<1797 for r in load(p.stem) if 'sha256' in r}
        assert not seen.intersection(r['sha256'] for r in panel)
        count=min([30]+[sum(int(r['bytes']) for r in panel if r['kind']==name)//4194304 for name in ('native','text','packed')])
        assert count>=8
        names=['files-group','files-cycle']+(['files-random'] if id==1797 else ['w1','w4','w8','w12','w16','w20'])
        return [(name,count*3) for name in names]
    if id in (1796,1800):
        return [(s,146) for s in ('01-easy','02-medium','03-hard','04-random')]+[(str(n)+'-'+mix,n) for n in (23,39,57,77,89,120) for mix in ('012','123','0123','01')]
    if id in (1794,1795):return [(s,146) for s in ('01-easy','02-medium','03-hard','04-random')]+[('mixed',51)]+[(f'cycle{i}',i) for i in (39,57,146)]
    raise ValueError(id)
if len(sys.argv)>2:
    weights={}
    ranks={}
    waiting=[]
    with path.open('w',newline='',encoding='ascii') as f,Path(sys.argv[2]).open(encoding='utf-8-sig') as src:
        f.write('method,old,many,one,rank,'+next(src))
        def write(line):
            k=line.split(',',6)
            f.write(weights[k[0],k[5]]+','+str(ranks[k[0],k[2],k[5]])+','+line)
        for line in src:
            fields=line.strip().split(',')
            if fields[0]=='weight':
                weights[fields[1],fields[2]]=','.join(fields[3:])
            elif fields[0]=='order':
                for j,v in enumerate(fields[3:]):ranks[fields[1],fields[2],v]=j
                for row in waiting:write(row)
                waiting.clear()
            elif fields[1]=='-1':waiting.append(line)
            else:write(line)
        assert not waiting
def load(i):
    with path.with_name(f'{i}.csv').open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
base=load(1765)
previous={}
if id in (1796,1800):
    for r in load(1791):
        if r['mode']=='0' and r['trial']=='-1':previous[r['layout'],r['frame']]=r['packed'],r['tag'],r['raw']
details=[r for r in load(1793) if r['pass']==r['mode']=='0']
data=load(id)
it=iter(data)
metric=runpy.run_path(str(Path(__file__).with_name('finish-tail.py')))['metric']
print('layout peak MiB, median wall ms, spread ms, plan us, change vs FIFO and wins')
alltimes=[]
for ix,(name,n) in enumerate(layouts()):
    width=int(name[1:]) if name.startswith('w') else 20
    first=None
    stats=[[] for _ in range(4)]
    for t in range(-1,12):
        for j in range(4):
            m=(max(0,t)+(0,1,3,2)[j])%4
            g=[next(it) for i in range(n)]
            for i,r in enumerate(g):
                assert (r['layout'],int(r['trial']),int(r['mode']),int(r['codec']),r['op'],int(r['frame']))==(name,t,m,1765,'d',i)
                assert int(r['cycles'])>0 and 0<=int(r['worker'])<width and float(r['plan'])<=float(r['start'])
                if width==1:assert r['cpu']==r['end_cpu']=='0'
                raw=int(r['raw'])
                assert int(r['old'])==raw//8+(0 if r['method']=='139' else min(int(r['packed']),raw//2))
                if id in (1796,1800) and ix>=4:assert previous[name,str(i)]==(r['packed'],r['tag'],r['raw'])
                k=ix*146+i if name[:1]=='0' else (i%4)*146+i//4 if name.startswith('cycle') else None
                if k!=None and t==-1:
                    b=base[k]
                    assert r['raw']==b['raw'] and r['packed']==b['packed'] and r['method']==b['tag']
                    d=details[k]
                    cmd,tok,tiles,count=(int(d[key]) for key in ('cmd','tokens','tiles','records'))
                    if id==1794:
                        assert int(r['many'])==raw*5+1280*count+3*16384*tiles+32*cmd+9*tok
                        assert int(r['one'])==(3 if r['method']=='139' else 6)*raw+2304*count+8*16384*tiles+336*cmd+40*tok
                    else:
                        w=int(r['old'])+4096*tiles
                        if r['method']=='139':w=raw//8+32*count
                        if r['method']=='175' and int(r['packed'])>=3*raw//4:w=raw//8+raw//16
                        assert int(r['many'])==int(r['one'])==w
            key=[tuple(r[k] for k in ('raw','packed','tag','method','old','many','one')) for r in g]
            if first is None:first=key
            assert first==key
            ranks=[int(r['rank']) for r in g]
            assert sorted(ranks)==list(range(n))
            expected=sorted(range(n),key=lambda i:0 if m==0 else -int(g[i][('','old','many','one')[m]]))
            if id==1795 and m==3:
                expected=list(range(max(0,n-40)))+[i for i in expected if i>=n-40]
            if id>=1796 and m>=2:
                prefix=max(0,n-width*2)
                w=[int(r['many']) for r in g[prefix:]]
                avg=sum(w)//len(w)
                active=width>1 and n>width and sum(abs(v-avg) for v in w)>sum(w)//4
                if width<=1 or n<=width or (m==3 and not active):expected=list(range(n))
                else:expected=list(range(prefix))+[i for i in expected if i>=prefix]
            assert all(ranks[i]==j for j,i in enumerate(expected))
            if t>=0:stats[m].append(metric(g))
    times=[[r[0] for r in v] for v in stats]
    alltimes.append(times)
    if id in (1797,1799):
        if not ix:grouped=first
        else:assert sorted(first)==sorted(grouped)
        if ix==1:assert first==[grouped[(j%3)*(n//3)+j//3] for j in range(n)]
        if ix==2:shuffled=first
        if ix>2:assert first==shuffled
        print('bytes',sum(int(r['raw']) for r in g),sum(int(r['packed']) for r in g))
    print(name,round(int(g[-1]['peak'])/2**20,2),int(active) if id>=1796 else '-')
    for m,v in enumerate(stats):
        d=[100*(a/b-1) for a,b in zip(times[m],times[0])]
        print(m,*[round(median(r[k] for r in v)*(1000 if k==7 else 1),3) for k in (0,3,7)],round(median(d),2),sum(x<0 for x in d))
assert next(it,None) is None
print('restores',len(data))
def aggregate(groups):
    sums=[[sum(a[m][t] for a in groups) for t in range(12)] for m in range(4)]
    for m,v in enumerate(sums):
        print(m,round(median(v),3),end=' ')
        for base in sums[:2]:
            d=[100*(a/b-1) for a,b in zip(v,base)]
            print(round(median(d),3),sum(x<0 for x in d),end=' ')
        print()
if id in (1794,1795,1796,1800):
    aggregate(alltimes[:4])
    aggregate(alltimes[4:])
    if id in (1796,1800):
        for mix in ('012','123','0123','01'):
            print(mix)
            aggregate([v for v,(name,n) in zip(alltimes,layouts()) if name.endswith('-'+mix)])
elif id==1799:aggregate([alltimes[i] for i in (0,1,7)])
else:aggregate(alltimes)
