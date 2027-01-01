"""Report sums of within-frame medians for the uncompressed transform only."""
from pathlib import Path
import sys,csv
from statistics import median
path=Path(sys.argv[1])
first,last={"1167":(491,504),"1168":(505,516),"1169":(517,532),"1170":(533,544)}[path.stem]
modes=([488,507] if first>=517 else [488])+list(range(first,last+1))
with path.open(newline="") as f:
    rows=list(csv.DictReader(f))
assert [(int(r["block"]),int(r["trial"]),int(r["mode"])) for r in rows]==[
    (i,t,modes[(j+t*(7 if len(modes)%7 else 5)+i*3)%len(modes)]) for i in range(16) for t in range(7) for j in range(len(modes))]
active=[]
for i in range(16):
    counts={int(r["active"]) for r in rows if int(r["block"])==i}
    assert len(counts)==1
    active.append(counts.pop())
print("active KiB",sum(active)*16)
def times(m,field):
    times=[float(r[field]) for r in rows if int(r["mode"])==m]
    return [median(times[i:i+7]) for i in range(0,len(times),7)]
for m in modes:
    values=[]
    for k in ("forward_us","inverse_us"):
        samples=times(m,k)
        base=times(488,k)
        assert min(samples)>0
        values.extend([round(sum(samples)/1000,3),round((sum(samples)/sum(base)-1)*100,2),sum(a<b for a,b in zip(samples,base))])
    print(m,*values)
