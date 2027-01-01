"""Generate the R42-R46 within-build table, including unseen panels."""
import csv
import sys
from pathlib import Path
from statistics import median

root = Path(__file__).resolve().parent
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow(["revision","panel","threads","policy","bytes","change_bytes","linked_packets",
              "pack_ms","pack_pct","pack_wins","unpack_ms","unpack_pct","unpack_wins"])
reference = {}
for rev in range(42,47):
    folder = root / f"desktop-r{rev}"
    for p in sorted(folder.glob("*.csv")) + sorted((folder / "fresh").glob("*.csv")):
        rows = list(csv.DictReader(p.open(encoding="utf-8-sig")))
        panel, width = p.stem.rsplit("-",1)
        arms = [int(t["policy"]) for t in rows[:4]]
        assert len(set(arms)) == 4 and arms[0] == 15
        assert [(int(t["trial"]),int(t["policy"])) for t in rows] == [
            (i,arms[(k+max(i,0))%4]) for i in range(-1,4) for k in range(4)]
        assert {t["threads"] for t in rows} == {width}
        assert len({(t["source"],t["raw"]) for t in rows}) == 1
        base = rows[0]
        identity = (base["source"],base["wire"],base["bytes"])
        assert reference.setdefault(panel,identity) == identity
        for arm in arms:
            part = [t for t in rows if int(t["policy"]) == arm]
            assert len({(t["wire"],t["bytes"],t["linked"],t["bundle"]) for t in part}) == 1
            first = part[0]
            if arm in (29,30):
                assert first["wire"] == base["wire"] and first["bytes"] == base["bytes"]
            data = [rev,panel,width,arm,first["bytes"],int(first["bytes"])-int(base["bytes"]),
                    int(first["bundle"])+int(first["linked"])]
            for key in ("pack_ms","unpack_ms"):
                a,b = ([float(t[key]) for t in rows[4:] if int(t["policy"])==i] for i in (15,arm))
                assert len(a)==len(b)==4 and min(a+b)>0
                changes = [100*(y/x-1) for x,y in zip(a,b)]
                data.extend([round(median(b),3),round(median(changes),2),sum(d<0 for d in changes)])
            out.writerow(data)
