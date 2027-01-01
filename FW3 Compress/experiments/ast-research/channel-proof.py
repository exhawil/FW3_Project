from pathlib import Path
import csv, sys
from statistics import median
from collections import Counter
root=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
def rows(i):
    return [{k:int(v) for k,v in r.items()} for r in read(root/f'{i}.csv')]
import runpy
data=list(runpy.run_path(str(Path(__file__).with_name('channel-cost.py')))['paired']())
assert len(data)==11467
all4,choice=Counter(),Counter()
for r,cost in data:
    key=r['set'],r['frame']
    all4[key]+=cost
    if r['n']>21845 or r['g16']>=224*16:choice[key]+=cost
print('min, all split, selected',sum(min(0,c) for _,c in data),sum(all4.values()),sum(choice.values()))
base=rows(1860)
assert len(base)==584
for i in (1876,1879,1881,1883):
    trial=rows(i)
    for a,b in zip(base,trial,strict=True):
        assert all(a[k]==b[k] for k in ('set','frame','raw','tag'))
        assert b['control']==a['packed']
        delta=all4 if i==1876 else choice
        assert b['packed']==b['control']+delta[b['set'],b['frame']]
        private=a['tag'] in (238,239)
        assert b['newtag']==a['tag']+(10 if i==1876 else 12)*private
        assert b['malformed']==(3+2*(a['tag']==238))*private
        assert b['wrongReader']==2*private
    print(i,sum(r['packed'] for r in trial),sum(r['malformed'] for r in trial),sum(r['wrongReader'] for r in trial))
for s in range(1,5):
    sub=[r for r in trial if r['set']==s]
    print(s,sum(r['control'] for r in sub),sum(r['packed'] for r in sub),
          sum(r['packed']<r['control'] for r in sub),sum(r['packed']>r['control'] for r in sub))
hold=read(root/'hold1888.csv')
seen={r.get('sha256','').lower() for p in root.glob('hold*.csv') if int(p.stem[4:])<1888 for r in read(p) if r.get('sha256')}
hashes={r['sha256'].lower() for r in hold}
assert len(hashes)==len(hold)==149 and not hashes&seen
data=rows(1888)
it=iter(data)
files=[]
for i,f in enumerate(hold):
    n=int(f['bytes'])
    assert 0<n<=4194304
    frames=[next(it) for j in range(14)]
    for j,r in enumerate(frames):
        t=j//2-1
        m=(i+t+1+(j%2))%2
        assert (r['file'],r['frame'],r['raw'],r['pass'],r['mode'])==(i,0,n,t,m)
        assert min(r[k] for k in ('enc','ec','dec','dc'))>0
        assert r['changed'] in (0,m)
    assert all(len({(r['packed'],r['changed']) for r in frames if r['mode']==m})==1 for m in (0,1))
    files.append((f['kind'],[[r for r in frames[2:] if r['mode']==m] for m in (0,1)]))
assert next(it,None) is None
for kind in ['all']+sorted({k for k,_ in files}):
    sub=[f for k,f in files if kind=='all' or k==kind]
    diff=[f[1][0]['packed']-f[0][0]['packed'] for f in sub]
    print(kind,len(sub),sum(f[0][0]['raw'] for f in sub),sum(diff),sum(x<0 for x in diff),sum(x>0 for x in diff))
    for m in (0,1):
        print(m,sum(f[m][0]['packed'] for f in sub),*[round(sum(median(r[k] for r in f[m]) for f in sub)/1e6,3) for k in ('enc','dec','ec','dc')])
guard=rows(1886)
assert len(guard)==714
for a,b in zip(guard,rows(1837),strict=True):
    assert all(a[k]==b[k] for k in ('shape','bytes','capacity'))
    assert 0<=a['written']<=a['capacity']
    if a['capacity']==4718592:assert a['written']>0
print('guarded',len(guard),sum(r['written']==0 for r in guard),sum(r['tag'] in (250,251) for r in guard))
for r,(w,i) in zip(rows(1887),[(w,i) for w in (1,20) for i in (1860,1879,1881,1883)],strict=True):
    assert (r['id'],r['workers'],r['frames'])==(i,w,146)
    assert r['packed']==sum(x['control' if i==1860 else 'packed'] for x in trial if x['set']==2)
    assert r['peak']>=r['prePeak'] and r['maxCharge']>=r['preCharge']
    print('memory',i,w,round(r['peak']/2**20,3),round(r['maxCharge']/2**20,3))
assert rows(1885)==[dict(totals=43690,pairs=954473585,histograms=174760)]
assert rows(1889)==[dict(sections=1831,triples=970962,symbols=33,rejected=7321)]
# Attribute every decoded byte and each encoded field in the unchanged control.
wire,volume=rows(1863),rows(1864)
for s in (1,2,3,4,0):
    inp=Counter()
    out=Counter()
    for a,b,c in zip(wire,volume,base,strict=True):
        if s and a['set']!=s:continue
        assert all(a[k]==b[k]==c[k] for k in ('set','frame','raw','packed'))
        assert a['type']==c['tag']
        n=a['seq'] if a['type'] in (238,239) else 0
        packet=dict(own=n+a['coded']+a['dict']+a['records'],
            other=a['rle']+a['seq']-n+a['stock']-a['stockPlain']-a['stockHead'],
            direct=a['sparse']+a['plain']+a['storedWire']-3*a['stored']+a['stockPlain'],
            framing=a['outer']+a['zhead']+3*a['stored']+a['stockHead'])
        raw=dict(own=b['copy']+b['literal']+b['sparse'],other=b['other'],direct=b['direct'])
        assert sum(raw.values())==a['raw'] and sum(packet.values())==a['packed']
        assert packet['direct']==raw['direct'] and min(packet.values())>=0
        inp.update(raw)
        out.update(packet)
    for name,x in (('raw',inp),('packet',out)):
        coded=x['own']+x['other']
        print(s,name,dict(x),round(100*x['own']/sum(x.values()),4),round(100*x['own']/coded,4) if coded else None)
