"""Paired medians at frame and file level. Run the layout validators first."""
import csv
from collections import defaultdict
from pathlib import Path
from statistics import median
import sys

for name in sys.argv[1:]:
    path = Path(name)
    with path.open(encoding="utf-8-sig") as f:
        rows = list(csv.DictReader(f))
    files = "file" in rows[0]
    unit = "file" if files else "frame"
    trial = "trial" if files else "pass"
    fields = ("enc", "dec") if files else ("enc", "ec", "dec", "dc")
    for group in sorted({r.get("set", "hold") for r in rows}):
        for field in fields:
            frames = defaultdict(list)
            for r in rows:
                if r.get("set", "hold") != group or int(r[trial]) < 0:
                    continue
                frames[r[unit], r["frame"], int(r["mode"])].append(float(r[field]))
            totals = defaultdict(lambda: [0., 0., 0.])
            for (key, frame, mode), samples in frames.items():
                assert len(samples) == 6 and min(samples) > 0
                totals[key][mode] += median(samples)
            assert all(min(row) > 0 for row in totals.values())
            for mode in (1, 2):
                changes = [100*(row[mode]/row[0]-1) for row in totals.values()]
                combined = 100*(sum(row[mode] for row in totals.values())/
                                sum(row[0] for row in totals.values())-1)
                print(path.stem, group, field, mode, len(changes),
                      sum(d < 0 for d in changes), round(median(changes), 3),
                      round(combined, 3))
