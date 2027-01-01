"""Check every indexed frame against 1146 and attribute actual slot reuse."""
import csv
import sys
from collections import Counter, defaultdict
from pathlib import Path

path = Path(sys.argv[1])
def read(p):
    with p.open(newline="") as f:
        for r in csv.DictReader(f):
            yield (r["set"], int(r["block"])), r

expected = {k for k, r in read(path.parent / "1143.csv") if r["test"] == "0"}
sizes = {k:int(r["bytes"]) for k,r in read(path.parent / "1146.csv")
         if r["mode"]=="345" and r["trial"]=="0"}
frames = defaultdict(dict)
for k,r in read(path):
    r.pop("set")
    group = int(r.pop("group"))
    assert group not in frames[k]
    frames[k][group] = {s:int(v) for s,v in r.items()}
assert set(frames) == expected and len(expected)==35
counts = defaultdict(Counter)
for k,rows in frames.items():
    assert set(rows)==set(range(18))
    a=rows[0]
    assert a["bytes"]==sizes[k] and a["pairs"]>0
    for g, r in rows.items():
        assert all(a[x]==r[x] for x in ("pairs","direct","repeat","backfills","bytes","route"))
        assert 0<=r["substitute"]<=r["uses"]<=r["writes"]
        assert 0<=r["short"]<=r["uses"] and 0<=r["identical"]<=r["writes"]
        assert r["writes"]==rows[g^1]["writes"]
        counts[k[0],g].update(r)
    assert a["writes"]==a["pairs"]-a["direct"]-a["repeat"]
    assert sum(rows[g]["writes"] for g in (2,4,6))==a["direct"]
    assert sum(rows[g]["writes"] for g in (8,10,12))==a["repeat"]
    assert sum(rows[g]["writes"] for g in (14,16))==a["backfills"]
    assert sum(r["uses"] for r in rows.values())==a["direct"]
    assert sum(r["matched"] for r in rows.values())<=4194304

for name in sorted(set(k[0] for k in frames)):
    print(name,"source writes repeatedKey% uses use% short% interchangeable% matchBytes")
    for g in range(18):
        r=counts[name,g]
        def pct(x,y):
            return round(100*r[x]/r[y],2) if r[y] else "-"
        print(g,r["writes"],pct("identical","writes"),r["uses"],pct("uses","writes"),
              pct("short","uses"),pct("substitute","uses"),r["matched"])
    print("total", *(sum(counts[name,g][x] for g in range(18))
                      for x in ("writes","uses","matched","substitute")))
print("verified",len(frames))
