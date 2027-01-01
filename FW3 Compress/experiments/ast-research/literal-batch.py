import csv,sys
from pathlib import Path
from statistics import median
root=Path(sys.argv[1])
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
run=int(sys.argv[2]) if len(sys.argv)>2 else 1938
modes={1938:9,1939:18}[run]
it=iter(read(run))
for s in (1,2):
    groups=[r for r in read(1937) if r['set']==s and r['pass']==0 and r['sections']]
    ns={}
    for g in groups:
        i=g['frame']
        for t in range(-1,5):
            for j in range(modes):
                r=next(it)
                m=(j+i+t+1)%modes
                assert (r['set'],r['frame'],r['trial'],r['mode'])==(s,i,t,m)
                assert r['parts']==g['sections'] and r['packed']==g['packed']
                headers=g['expanded']+g['raw']-r['expanded']
                assert 0<=headers<=3*g['sections'] and headers%3==0 and r['ns']>0
                assert 136<=r['source']-g['wire']-g['raw']<=200
                ns[i,t,m]=r['ns']
    def sums(m):
        return [sum(ns[g['frame'],t,m] for g in groups)/1e6 for t in range(5)]
    print(s,len(groups),sum(g['sections'] for g in groups))
    for m in range(modes):
        a=sums(m)
        print(m,*[round(x,3) for x in a],round(median(a),3),
              round(median([100*(x/y-1) for x,y in zip(a,sums(0))]),3))
assert next(it,None) is None
