from pathlib import Path
import csv,sys
from statistics import median
root=Path(sys.argv[1])
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in row.items()} for row in csv.DictReader(f)]
base={(r['set'],r['frame']):r for r in read(1929)}
data=iter(read(1937))
for s in (1,2):
    samples=[]
    for i in range(146):
        group=[next(data) for _ in range(4)]
        for t,r in enumerate(group,-1):
            assert (r['set'],r['frame'],r['pass'],r['packed'])==(s,i,t,base[s,i]['packed'])
            assert 0<r['dec'] and 0<r['enc']
            assert r['table']+r['symbols']<=r['literal']
            r['check']=r['plainHash']+r['mapHash']
            r['other']=r['dec']-sum(r[k] for k in ('literal','check','inverse','copy','read'))
            assert r['other']>=0
        samples.append(group[1:])
    print(s)
    for k in ('dec','read','copy','literal','table','symbols','inverse','check','other','sections','tokens','expanded'):
        values=[sum(g[t][k] for g in samples) for t in range(3)]
        print(k,median(values) if k in ('sections','tokens','expanded') else round(median(values)/1e6,3))
assert next(data,None) is None
