"""Verify all holdout rotations including the discarded warmup."""
import csv
from statistics import median
from pathlib import Path
import sys

with Path(sys.argv[1]).open(newline="") as f:
    rows=list(csv.DictReader(f))
modes=[420,488,507,534] if Path(sys.argv[1]).stem=="1172" else [420,466,485,486]
if Path(sys.argv[1]).stem in ("1175","1176"):modes=[420,534,548,550]
extent=Path(sys.argv[1]).stem=="1183"
if extent:modes=[548,567,572,573]
overlap=Path(sys.argv[1]).stem=="1189"
if overlap:modes=[573,584,588,596]
assert [(int(r["input"]),int(r["trial"]),int(r["mode"])) for r in rows]==[
    (i,t,modes[(t+1+j)%4]) for i in range(4) for t in range(-1,8) for j in range(4)]
for i in range(4):
    data=[r for r in rows if int(r["input"])==i]
    assert len({(r["bytes"],r["xxh3"],r["frames"]) for r in data})==1
    for m in modes:
        a=[r for r in data if int(r["mode"])==m]
        assert len({(r["packed"],r["filtered"]) for r in a})==1
        n,size,count,frames=(int(a[0][key]) for key in ("bytes","packed","filtered","frames"))
        assert 0<=count<=frames==(n+4194303)//4194304
        if overlap:
            if m==573:ref,filtered=size,count
            else:assert count==filtered
            if m==584:control=size
            if m==596:assert size==control
        elif extent:
            if m==548:ref,filtered=size,count
            else:assert (size,count)==(ref,filtered)
        elif m==420:
            assert count==0
            ref=size
        if not count and not overlap:assert size==ref
        if m==488:reference=(size,count)
        if m in (507,534) and 488 in modes:assert (size,count)==reference
        if m==534:filtered=count
        if not extent and m in (548,550):assert count<=filtered
        times=[median(float(r[key]) for r in a[1:])/1000 for key in ("enc_us","dec_us")]
        assert min(times)>0
        print(i,m,n,size,ref-size,count,frames,*(round(v,3) for v in times))

if overlap:
    # Sum per-file median times. No comparison across machines.
    def totals(m):
        files=[[r for r in rows if int(r["mode"])==m and int(r["input"])==i and int(r["trial"])>=0]
               for i in range(4)]
        return (sum(int(g[0]["packed"]) for g in files),
                *(sum(median(float(r[k]) for r in g) for g in files)/1000 for k in ("enc_us","dec_us")))
    first=totals(modes[0])
    for m in modes:
        total=totals(m)
        print("sum",m,*(round(x,4) for x in total),"change %",*(round(100*(x/y-1),3) for x,y in zip(total,first)))
