"""Check the new counters against independent run 1091."""
import csv
from pathlib import Path
import sys
from collections import Counter

def read(path):
    with path.open(newline="") as f:
        return list(csv.DictReader(f))

path=Path(sys.argv[1])
records=read(path)
reference=read(path.parent/"1091.csv")
sets={"01-easy","02-medium","03-hard"}
assert {r["set"] for r in records}==sets
for group in sorted(sets):
    rows=[r for r in records if r["set"]==group]
    for length in ("5","6"):
        earlier=[r for r in reference if r["mode"]=="4" and r["set"]==group and r["length_max"]==length]
        now=[r for r in rows if r["len"]==length]
        assert len(earlier)==7 and now
        assert sum(int(r["missing"]) for r in now)==sum(int(r["missing"]) for r in earlier)
        assert sum(int(r["matches"]) for r in now if r["whole"]=="1")==sum(int(r["whole_missing"]) for r in earlier)
    print(group,"missed bytes",sum(int(r["missing"]) for r in rows))
    whole=[r for r in rows if r["whole"]=="1"]
    total=sum(int(r["matches"]) for r in whole)
    print("whole matches",total)
    for category in ("profile","start","best"):
        counts=Counter()
        for r in whole:
            counts[r[category]]+=int(r["matches"])
        print(category,dict(counts.most_common()))
    for field in ("source","target","both","any_source","any_target","any_both"):
        print(field,round(100*sum(int(r[field]) for r in whole)/total,2),end=" ")
    print()
