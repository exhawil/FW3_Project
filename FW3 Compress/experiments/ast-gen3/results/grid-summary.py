"""Reconstruct four-arm file trial medians against the first arm."""
import csv, sys
from pathlib import Path
from statistics import median

root = Path(__file__).resolve().parent
def load(path):
    with path.open(encoding="utf-8-sig") as stream:
        return list(csv.DictReader(stream))

out=csv.writer(sys.stdout,lineterminator="\n")
out.writerow(["sample","panel","arm","bytes","pack_ms","paired_pct","wins",
              "cpu_ms","peak_mib","oracle_restore_ms","read_bytes"])
for arg in sys.argv[1:]:
    folder=Path(arg)
    for p in sorted(folder.glob("0?-*.csv")):
        r=load(p)
        ref=load(root/"desktop-r51"/"final"/p.name)[0]["bytes"]
        assert len(r)==20 and {row["bytes"] for row in r}=={ref}
        arms=[r[i]["arm"] for i in (0,1,3,2)]
        assert len(set(arms))==4
        assert [(int(t["trial"]),t["arm"]) for t in r]==[
            (t,arms[(max(t,0)+k)%4]) for t in range(-1,4) for k in (0,1,3,2)]
        assert min(int(t["read_bytes"]) for t in r)>=610000000
        for arm in arms:
            rows=[t for t in r[4:] if t["arm"]==arm]
            def med(key,scale=1):
                return round(median(float(t[key])/scale for t in rows),3)
            if arm==arms[0]: control=rows
            delta=[100*(float(y["pack_ms"])/float(x["pack_ms"])-1) for x,y in zip(control,rows)]
            out.writerow([folder.name,p.stem,arm,ref,med("pack_ms"),round(median(delta),2),
                          sum(d<0 for d in delta),med("cpu_ms"),med("pack_peak",1<<20),
                          med("unpack_ms"),med("read_bytes")])
