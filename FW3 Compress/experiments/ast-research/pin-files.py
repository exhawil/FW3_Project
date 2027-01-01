from pathlib import Path
from statistics import median
import csv,sys
root=Path(sys.argv[1]).parent
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(x) for k,x in r.items()} for r in csv.DictReader(f)]
data=read(1862)
ref={(r['file'],r['frame'],int(r['mode']==5)):r for r in read(1858) if r['pass']==0 and r['mode']!=4}
assert len(data)==4046 and len(ref)==578
it=iter(data)
frames=[]
for i,j in sorted({(i,j) for i,j,m in ref}):
    v=[next(it) for x in range(14)]
    for t in range(-1,6):
        for k in range(2):
            m=(i+j+t+1+k)&1
            r=v[2*(t+1)+k]
            assert (r['pass'],r['mode'])==(t,m)
            assert all(r[x]==ref[i,j,m][x] for x in ('file','frame','raw','packed','changed'))
            assert min(r[x] for x in ('enc','dec','ec','dc'))>0
    frames.append(v[2:])
assert next(it,None) is None
for f in (frames,[a for a in frames if any(r['changed'] for r in a)]):
    print(len(f),'frames')
    for m in (0,1):
        print(m,sum(next(r['packed'] for r in a if r['mode']==m) for a in f),
              *[round(sum(median(r[k] for r in a if r['mode']==m) for a in f)/1e6,3)
                for k in ('enc','dec','ec','dc')])
