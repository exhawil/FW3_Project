import csv,sys
from pathlib import Path
from statistics import median
root=Path(sys.argv[1])
def rows(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):yield {a:int(b) for a,b in r.items()}
base={r['frame']:r for r in rows(1970) if r['set']==3 and r['newtag']==139}
screen=list(rows(1976))
assert len(base)==len(screen)==124
for r,f in zip(screen,base.values(),strict=True):
    assert (r['frame'],r['raw'],r['base'])==(f['frame'],f['raw'],f['packed'])
    assert r['hits']*12<=r['added']<=r['raw'] and r['packed']<=r['raw']+13
    for k in ('before','after','near','same','zero','pair','ascii','small'):assert r[k]<=r['added']
    assert max(r['before'],r['after'])<=r['near']<=r['before']+r['after']
print('screen', {k:sum(r[k] for r in screen) for k in screen[0] if k!='frame'})
def analyze(i,n):
    it=iter(rows(i))
    totals=[[] for _ in range(n)]
    for index,f in base.items():
        sets=[[] for _ in range(n)]
        for t in range(-1,5):
            for k in range(n):
                m=k if t<0 else (index+3*t+(n-1-k if t%2 else k))%n
                r=next(it)
                assert (r['frame'],r['trial'],r['mode'],r['raw'])==(index,t,m,f['raw'])
                assert min(r['enc'],r['dec'])>0 and 13<=r['packed']<=r['raw']+13
                if m==0:assert r['packed']==f['packed']
                if t>=0:
                    for key in ('packed','count'):assert r[key]==sets[m][0][key]
                sets[m].append(r)
        for m,v in enumerate(sets):totals[m].append(v)
    assert next(it,None) is None
    def total(m,k):return sum(median(x[k] for x in r[1:]) for r in totals[m])/1e6
    def size(m,k):return sum(v[0][k] for v in totals[m])
    print('run mode packed records saved enc_ms dec_ms delta_enc delta_dec wins_size_vs1')
    assert size(0,'packed')-size(1,'packed')==1269349
    for m in range(n):
        print(i,m,size(m,'packed'),size(m,'count'),size(0,'packed')-size(m,'packed'),
            *[round(total(m,k),3) for k in ('enc','dec')],
            *[round(100*(total(m,k)/total(0,k)-1),2) for k in ('enc','dec')],
            sum(a[0]['packed']<b[0]['packed'] for a,b in zip(totals[m],totals[1])))
analyze(1977,10)
if (root/'1978.csv').exists():analyze(1978,10)
if (root/'1979.csv').exists():analyze(1979,10)
