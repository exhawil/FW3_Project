"""Validate timed matrices against the 195 reference sizes in 1111."""
from pathlib import Path
from statistics import median
import csv,sys

folder=Path(sys.argv[1])
def read(path):
    with path.open(newline="") as f:return list(csv.DictReader(f))
ref={r["set"]:int(r["bytes"]) for r in read(folder.parent/"1111"/"one.csv") if r["mode"]=="195"}
modes={"1113":[195,206,207,208],"1114":[195,209,210,211],"1115":[195,212,213,214]}[folder.name]
groups=["03-hard","04-random"]
for workers,name in [(1,"one.csv"),(20,"multi.csv")]:
    rows=read(folder/name)
    assert [(int(r["workers"]),r["set"],int(r["trial"]),int(r["mode"])) for r in rows]==[
        (workers,g,t,modes[(j+t+1)%4]) for g in groups for t in range(-1,4) for j in range(4)]
    for g in groups:
        print(workers,g,"mode bytes encode_ms decode_ms enc_win dec_win")
        for m in modes:
            batch=[r for r in rows if r["set"]==g and int(r["mode"])==m]
            for r in batch:
                assert int(r["bytes"])==ref[g]
                assert sum(int(r[k]) for k in ["flat","text","other"])==146
            enc,dec=[[float(r[k]) for r in batch[1:]] for k in ("enc_ms","dec_ms")]
            assert min(enc+dec)>0
            if m==195:e0,d0=enc,dec
            print(m,ref[g],round(median(enc),3),round(median(dec),3),
                  sum(x<y for x,y in zip(enc,e0)),sum(x<y for x,y in zip(dec,d0)))
