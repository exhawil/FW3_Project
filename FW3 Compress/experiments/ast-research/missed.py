"""Check command and covered-byte counts against the independent frame parser."""
import csv
import sys
from pathlib import Path
from collections import Counter
from account import read

path=Path(sys.argv[1])
account=read(path.parent/"1090.csv")
with path.open(newline="") as f:
    rows=list(csv.DictReader(f))
assert len(rows)==630
for name in ["02-medium","03-hard","01-easy"]:
    for mode in (79,4):
        data=[r for r in rows if r["set"]==name and int(r["mode"])==mode]
        assert len({(r["length_max"],r["distance_max"]) for r in data})==105
        for metric,field in [("covered","matches"),("sequences","sequences")]:
            assert sum(int(r[metric]) for r in data)==sum(v[field] for v in account[name,mode].values())
    print(name,"Zstd4 matches absent in mode 79")
    for axis in ["length_max","distance_max"]:
        distribution=Counter()
        for r in data:
            assert int(r["missing"])<=int(r["covered"])
            distribution[int(r[axis])]+=int(r["missing"])
        print(axis,dict(sorted(distribution.items())))
    total=sum(distribution.values())
    extra=sum(v["matches"] for v in account[name,79].values())+total-sum(v["matches"] for v in account[name,4].values())
    print("only 4",total,"only 79",extra)
