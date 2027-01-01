"""Check archive sizes and alternating orders. Summarize against R51 or R54."""
import csv
import sys
from pathlib import Path
from statistics import median

root = Path(__file__).resolve().parent
def read(path):
    with path.open(encoding="utf-8-sig") as f:
        return list(csv.DictReader(f))

out = csv.writer(sys.stdout,lineterminator="\n")
metrics = ("pack_ms","unpack_ms","pack_peak_mib","unpack_peak_mib")
out.writerow(["control","candidate","panel","bytes"]+[k+"_"+s for k in metrics
              for s in ("base","test","paired_pct","wins")])
for rev in (54,55,56):
    folder = root / f"desktop-r{rev}"
    for path in sorted(folder.glob("*.csv"))+sorted((folder/"final").glob("*.csv")):
        records = read(path)
        assert [(int(t["trial"]),int(t["arm"])) for t in records]==[
            (i,x^(max(i,0)%2)) for i in range(-1,4) for x in range(2)]
        expected = read(root/"desktop-r51"/"final"/path.name)[1]["bytes"]
        assert {t["bytes"] for t in records} == {expected}
        row = [54 if rev==55 else 51,str(rev)+("-final" if path.parent.name=="final" else ""),path.stem,expected]
        for metric in metrics:
            key = metric.removesuffix("_mib")
            scale = 1048576 if key!=metric else 1
            a,b = ([float(t[key])/scale for t in records[2:] if t["arm"]==arm] for arm in "01")
            assert min(a+b)>0
            delta = [100*(y/x-1) for x,y in zip(a,b)]
            row.extend([round(median(a),3),round(median(b),3),round(median(delta),2),sum(d<0 for d in delta)])
        out.writerow(row)
