"""Verify warm-ups, eight alternating trials and guarded round trips."""
import csv
from pathlib import Path
import sys
from statistics import median
root=Path(sys.argv[1])
def load(file):
    with (root/file).open(newline="",encoding="utf-8-sig") as src:
        return list(csv.DictReader(src))

tested=load("foreign.csv")
groups={".h":3,".js":1,".idl":7}
assert [(r["extension"],int(r["trial"]),int(r["candidate"])) for r in tested]==[
    (ext,t,(t+1+j)%2) for ext in groups for t in range(-1,8) for j in range(2)]
print("type files bytes345 bytes420 delta enc345 enc420 dec345 dec420 winsEnc winsDec")
totals=[0]*6
for ext,n in groups.items():
    rows=[r for r in tested if r["extension"]==ext]
    assert all(int(r["raw"])==n*4194304 and int(r["files"])>0 for r in rows)
    assert len({r["files"] for r in rows})==1
    def column(k,c):
        return [r[k] for r in rows if int(r["candidate"])==c]
    assert all(len(set(column("bytes",c)))==1 for c in range(2))
    sizes=[int(column("bytes",c)[0]) for c in range(2)]
    times=[]; wins=[]
    for field in ("enc","dec"):
        a,b=([float(v) for v in column(field,c)[1:]] for c in range(2))
        assert min(*a,*b)>0
        times.extend((median(a),median(b)))
        wins.append(sum(y<x for x,y in zip(a,b)))
    print(ext,rows[0]["files"],*sizes,sizes[1]-sizes[0],*(round(v,4) for v in times),*wins)
    totals=[u+v for u,v in zip(totals,sizes+times)]
print("sum",*(round(v,4) for v in totals))
cutoff=load("cutoff.csv")
assert cutoff==[{"matched":"44","cross_decodes":"88","bad_digest_rejected":"44"}]
edges=load("edges.csv")
assert len(edges)==1 and 0<int(edges[0]["changed"])<=84
assert edges[0]["cases"]=="140" and edges[0]["cross_decodes"]=="280" and edges[0]["rejections"]=="420"
print("verified",len(tested),"batches and",sum(groups.values())*18,"frame round trips")
