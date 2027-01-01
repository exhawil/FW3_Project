"""Analyze actual compressed frame changes after dropping command classes."""
import csv
import sys
from pathlib import Path

path = Path(sys.argv[1])
with (path.parent / "1134.csv").open(newline="") as f:
    old = {(r["set"], int(r["block"])): int(r["bytes"]) for r in csv.DictReader(f)
           if r["mode"] == "285" and r["trial"] == "0"}
with path.open(newline="") as f:
    rows = list(csv.DictReader(f))
data = {}
for row in rows:
    key = (row.pop("set"), int(row.pop("block")))
    test = int(row.pop("test"))
    r = {k: int(v) for k, v in row.items()}
    assert key in old and (key, test) not in data
    assert r["profile"] in (74, 77) and r["blocks"] >= 32
    assert 0 <= r["removed"] <= r["commands"] and 0 <= r["omitted"] <= r["matched"] <= 4194304
    if test == 0:
        assert old[key] == r["bytes"] and not (r["removed"] or r["changed"])
    data[key, test] = r
frames = {k for k, _ in data}
assert len(frames) == 35 and all((s, i) in frames for s in ("01-easy", "02-medium") for i in range(16))
assert set(data) == {(k, t) for k in frames for t in range(15)}
for group in sorted({k[0] for k in frames}):
    keys = sorted(k for k in frames if k[0] == group)
    print(group, len(keys), "frames", "text", sum(data[k, 0]["profile"] == 77 for k in keys))
    print("test deltaBytes removed omitted changed improved")
    for t in range(15):
        def total(name):
            return sum(data[k, t][name] for k in keys)
        delta = [data[k, t]["bytes"] - old[k] for k in keys]
        if t == 0:
            print({k: total(k) for k in ("bytes", "blocks", "raw", "commands", "discarded", "matched")})
        print(t, sum(delta), total("removed"), total("omitted"), total("changed"), sum(x < 0 for x in delta))
print("verified", len(rows), "and", len(frames), "controls")
