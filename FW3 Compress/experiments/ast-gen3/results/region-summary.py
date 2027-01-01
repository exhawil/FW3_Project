"""Run from the Gen3 results tree. Pack includes planning. Costs in ms."""
import csv
import sys
from pathlib import Path
from statistics import median

root=Path(__file__).resolve().parent
def read(p):
    with p.open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))

out=csv.writer(sys.stdout,lineterminator="\n")
out.writerow(["build","sample","panel","threads","policy","bytes","change_bytes","parts",
              "plan_ms","pack_ms","pack_pct","pack_wins","unpack_ms","unpack_pct","unpack_wins"])
identity={}
for build in range(57,62):
    folder=root/f"desktop-r{build}"
    for where in (folder,folder/"validation",folder/"files"):
        for p in sorted(where.glob("*.csv")):
            r=read(p)
            file=where.name=="files"
            arms=2 if build==61 else 4
            key="arm" if file else "policy"
            panel,width=(p.stem,"20") if file else p.stem.rsplit("-",1)
            assert [(int(t["trial"]),int(t[key])) for t in r]==[
                (i,(max(i,0)+k)%arms) for i in range(-1,4) for k in range(arms)]
            if not file:
                assert {t["threads"] for t in r}=={width}
                assert len({(t["source"],t["raw"]) for t in r})==1
            base=r[0]["bytes"]
            for mode in range(arms):
                part=[t for t in r if int(t[key])==mode]
                first=part[0]
                assert len({t["bytes"] for t in part})==1
                if not file:
                    assert len({(t["wire"],t["parts"],t["links"]) for t in part})==1
                    fingerprint=first["source"],first["wire"],first["bytes"]
                    assert identity.setdefault((panel,build if mode else 0,mode),fingerprint)==fingerprint
                else:
                    assert first["bytes"]==identity[(panel,build if mode else 0,mode)][2]
                row=[build,"file" if file else "memory",panel,width,mode,first["bytes"],
                     int(first["bytes"])-int(base),first.get("parts",""),
                     "" if file else round(median(float(t["plan_ms"]) for t in part[1:]),3)]
                for k in ("pack_ms","unpack_ms"):
                    a,b=([float(t[k]) for t in r[arms:] if int(t[key])==i] for i in (0,mode))
                    changes=[100*(y/x-1) for x,y in zip(a,b)]
                    row.extend([round(median(b),3),round(median(changes),2),sum(x<0 for x in changes)])
                out.writerow(row)
