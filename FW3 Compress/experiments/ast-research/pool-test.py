import csv
import itertools
import math
import statistics
import sys
from pathlib import Path

with (Path(sys.argv[1]) / "times.csv").open(encoding="utf-8-sig", newline="") as f:
    rows = list(csv.DictReader(f))
keys = ("layout", "codec", "weighted", "warm", "trial")
expected = set(itertools.product(range(3), (285, 316), range(2), range(2), range(8)))
table = {}
for row in rows:
    key = tuple(int(row[k]) for k in keys)
    if key not in expected or key in table or int(row["raw"]) != 51 * (4 << 20):
        raise ValueError(key)
    for operation, plan in (("enc", "eprep"), ("dec", "dprep")):
        a, b = float(row[operation]), float(row[plan])
        if not (math.isfinite(a) and a > b >= 0):
            raise ValueError(row)
    table[key] = row
if table.keys() != expected:
    raise ValueError("missing trials")
print("layout codec weighted warm bytes enc eprep dec dprep winsE winsD vs FIFO")
for layout in range(3):
    sizes = {int(v["bytes"]) for k, v in table.items() if k[0] == layout}
    if len(sizes) != 1 or min(sizes) <= 0:
        raise ValueError(sizes)
    size = sizes.pop()
    if layout < 2 and size != (80274617, 102683502)[layout]:
        raise ValueError("1139 mismatch")
    for codec, weighted, warm in itertools.product((285, 316), range(2), range(2)):
        def times(field, order):
            return [float(table[layout, codec, order, warm, t][field]) for t in range(8)]
        med = [round(statistics.median(times(name, weighted)), 4)
               for name in ("enc", "eprep", "dec", "dprep")]
        wins = [sum(x < y for x, y in zip(times(name, weighted), times(name, 0)))
                for name in ("enc", "dec")]
        print(layout, codec, weighted, warm, size, *med, *wins)
print("verified", len(table))
