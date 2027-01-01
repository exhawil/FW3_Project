from pathlib import Path
from statistics import median
import csv,sys
root=Path(sys.argv[1])
def rows(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in row.items()} for row in csv.DictReader(f)]
base=rows(1864)[:292]
meter=rows(1916)
assert len(meter)==1168
for i,b in enumerate(base):
    for t in range(-1,3):
        r=meter[4*i+t+1]
        assert all(r[k]==b[k] for k in ('set','frame','packed'))
        assert r['pass']==t and r['restored']==b['commands']
        assert r['read']+r['copy']<=r['dec'] and r['load']+r['pop']<=r['read']
for s in (1,2):
    block=meter[(s-1)*584:s*584]
    def ms(k):
        return round(sum(median(r[k] for r in block[i+1:i+4]) for i in range(0,584,4))/1e6,3)
    print(s,{k:ms(k) for k in ('dec','read','load','pop','copy')})
profile=rows(1917)
it=iter(profile)
for i,b in enumerate(base):
    n=meter[i*4]['reads']
    frame=[next(it) for _ in range(n)]
    for j,r in enumerate(frame):
        assert (r['set'],r['frame'],r['part'])==(b['set'],b['frame'],j)
        assert r['width']==(64 if r['cap']-r['len']>21*r['count'] else 32)
        assert r['fast']<=r['count'] and r['trail']<=r['len']<=r['pos']<=r['cap']
        assert r['prior']+r['pos']<=b['raw']
    assert sum(x['count'] for x in frame)==b['commands']
assert next(it,None) is None
for s in (1,2):
    for w in (32,64,0):
        group=[r for r in profile if r['set']==s and (not w or r['width']==w)]
        def total(k):return sum(r[k] for r in group)
        print(s,w,len(group),sum(r['count'] for r in group if not r['len']),{k:total(k) for k in ('count','empty','tail','overlap','nearby','fast','overlapBytes','single','shortGap','distant')})

from collections import Counter
def sweep(run,modes,rounds=3):
    sums=Counter()
    with (root/f'{run}.csv').open(encoding='utf-8-sig') as f:
        it=iter(csv.DictReader(f))
        for r in profile:
            for mode in modes:
                a=next(it)
                assert all(int(a[k])==r[k] for k in ('set','frame','part','count'))
                assert int(a['mode'])==mode and int(a['rounds'])==rounds
                for w in (0,r['width']):sums[mode,r['set'],w]+=int(a['ns'])
        assert next(it,None) is None
    for mode in modes:
        print(mode,*[round(sums[mode,s,w]/(rounds*1e6),3) for w in (0,32,64) for s in (1,2)])
sweep(1918,[99,*range(16)])
sweep(1919,[0,1,2,3,5,7],6)
