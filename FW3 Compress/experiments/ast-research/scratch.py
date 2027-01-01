"""Validate the 1142 fresh-process memory sweep and local cutoff test."""
import csv
from pathlib import Path
import sys

root = Path(sys.argv[1])
def read(name):
    with (root / name).open(encoding="utf-8-sig", newline="") as stream:
        return [{k: int(v) for k, v in row.items()} for row in csv.DictReader(stream)]

if read("cutoff.csv") != [dict(matched=44, cross_decodes=88, bad_digest_rejected=44)]:
    raise ValueError("cutoff validation failed")
rows = read("peak.csv")
workers = (1, 4, 8, 12, 16, 20)
if [(r["workers"], r["mode"]) for r in rows] != [(w, m) for w in workers for m in (285, 316)]:
    raise ValueError("incomplete worker sweep")
print("workers ws285 ws316 savedWS savedCommit savedCommitPerWorker (MiB)")
for a, b in zip(rows[::2], rows[1::2]):
    if a["bytes"] != 245824775 or b["bytes"] != a["bytes"]:
        raise ValueError("size mismatch")
    w = a["workers"]
    x, y = a["peak_ws"], b["peak_ws"]
    c = a["peak_commit"] - b["peak_commit"]
    print(w, *(round(v / 2**20, 3) for v in (x, y, x-y, c, c/w)))
