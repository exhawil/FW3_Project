"""Validate direct I/O counts and summarize three whole-run measurements."""
from pathlib import Path
from statistics import median
from collections import defaultdict
import csv
import sys

folder = Path(sys.argv[1])
out = csv.writer(sys.stdout, lineterminator="\n")
out.writerow("source dest ratio MiB qd read_MBps write_MBps total_MBps min_MBps max_MBps flush_ms".split())
for case in ("C", "D", "E", "CD", "C-sweep","D-sweep","E-sweep","CD-compare"):
    drive = case.split("-")[0]
    groups = defaultdict(list)
    with (folder / (case+".csv")).open() as data:
        for row in csv.DictReader(data):
            r,w = int(row["rr"]),int(row["wr"])
            block = float(row["MiB"])
            size = 1024 // block // max(r,w) * block
            for direction,ratio in (("read",r),("write",w)):
                # The first 256 KiB comparison printed integer MiB columns.
                # Verify exact byte counts from both independent rates and time.
                amount = float(row[direction+"MiB"])
                assert amount==ratio*size or (case=="CD-compare" and amount==int(ratio*size))
                rate = ratio*size*1048576 / (1000*float(row["ms"]))
                assert abs(rate - float(row[direction+"MBps"])) < 0.01
            total = size*(r+w)*1048576 / (1000*float(row["ms"]))
            assert abs(total - float(row["totalMBps"])) < 0.1
            assert float(row["flush_ms"]) <= float(row["ms"])
            if case=="CD-compare":
                assert (row["read"]+row["write"]) in ("CC","DD","CD") and block==0.25
            else:
                assert {row["read"], row["write"]} - {"-"} == set(drive)
            key = (row["read"],row["write"],f"{r}:{w}",block,int(row["qd"]))
            groups[key].append(row)
    assert len(groups) == (9 if case=="CD-compare" else 7 if case.endswith("-sweep") else 13 if len(drive)==1 else 6)
    for k, rows in groups.items():
        assert [int(row["trial"]) for row in rows] == [1,2,3]
        def values(field):
            return [float(row[field]) for row in rows]
        speeds = values("totalMBps")
        out.writerow([*k, *[round(median(values(f)),1) for f in ("readMBps","writeMBps","totalMBps")],
                      round(min(speeds),1),round(max(speeds),1),round(median(values("flush_ms")),3)])
