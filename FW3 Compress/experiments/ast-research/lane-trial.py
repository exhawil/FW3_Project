import csv,sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
with (path.parent/'1195.csv').open() as f:
    ref={(r["set"],int(r["frame"]),int(r["mode"])):(int(r["packed"]),int(r["route"]))
         for r in csv.DictReader(f) if r["trial"]=="0"}
groups={}
with path.open() as f:
    for row in csv.DictReader(f):
        r={k:(v if k=="set" else float(v) if k.endswith("_us") else int(v)) for k,v in row.items()}
        k=r["set"],r["frame"]
        groups.setdefault(k,[]).append(r)
        m=r["mode"]
        assert r["prefix"]==[0,4353,4353,4353,4353,4353,4353,0,1025,4097,16385][m]
        size,route=ref[k+(5 if m==1 else 0,)]
        assert route==r["route"]
        if m in (0,1,7):assert r["packed"]==size+r["prefix"]
        r["enc_us"]=r["train_us"]+r["encode_us"]
        r["dec_us"]=r["setup_us"]+r["decode_us"]
assert len(groups)==35 and set(groups)=={k[:2] for k in ref}
for k,rs in groups.items():
    assert [(r["trial"],r["mode"]) for r in rs]==[(t,(k[1]+3*(t+1)+j)%11) for t in range(-1,3) for j in range(11)]
    for m in range(11):
        assert len({(r["packed"],r["splits"]) for r in rs if r["mode"]==m or (m==5 and r["mode"]==6)})==1
for name in ("01-easy","02-medium","03-hard","all"):
    blocks=[rs for (s,i),rs in groups.items() if name in (s,"all")]
    print(name,len(blocks),"mode bytes saved splits train enc_total setup dec_total ms")
    for m in range(11):
        rows=[r for rs in blocks for r in rs if r["mode"]==m and r["trial"]==0]
        n=sum(r["packed"] for r in rows)
        if not m:base=n
        print(m,n,base-n,sum(r["splits"] for r in rows),
              *(round(sum(median(r[key] for r in rs if r["mode"]==m and r["trial"]>=0)
                          for rs in blocks)/1000,3) for key in ("train_us","enc_us","setup_us","dec_us")))
