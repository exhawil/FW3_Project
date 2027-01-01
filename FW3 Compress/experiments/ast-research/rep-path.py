"""Report real sealed frame sizes separately from the offline model."""
from collections import Counter
import csv,sys
from pathlib import Path
path=Path(sys.argv[1])
with path.open() as f:
    rows=[{k:(int(v) if k!="set" else v) for k,v in row.items()} for row in csv.DictReader(f)]
groups=["01-easy","02-medium","03-hard","04-random"]
assert [(r["set"],r["frame"],r["mode"]) for r in rows]==[(g,i,m) for g in groups for i in range(146) for m in range(4)]
with (path.parent/"1188"/"one.csv").open() as f:
    base={r["set"]:int(r["bytes"]) for r in csv.DictReader(f) if r["mode"]=="573"}
for i in range(0,len(rows),4):
    a=rows[i:i+4]
    for k in "route raw blocks commands explicit eligible old_bits".split():
        assert len({r[k] for r in a})==1
    assert a[0]["old_bits"]==a[0]["new_bits"] and not a[0]["changed"]
    assert a[1]["new_bits"]==min(r["new_bits"] for r in a)
    for r in a:
        assert 0<=r["eligible"]<=r["explicit"]<=r["commands"]
        assert r["forced"]+r["converted"]<=r["changed"]<=r["commands"]
        assert r["packed"]>0 and r["route"] in (42,74,77,243)
def summarize(group,rs):
    ctrl=rs[::4]
    n=sum(r["packed"] for r in ctrl)
    if group in groups:assert n==base[group] and sum(r["raw"] for r in ctrl)==610000000
    for mode in range(1,4):
        samples=rs[mode::4]
        stats=Counter()
        for r in samples:stats.update({k:v for k,v in r.items() if k!="set"})
        delta=[c["packed"]-r["packed"] for c,r in zip(ctrl,samples)]
        print(group,mode,stats["commands"],stats["explicit"],stats["eligible"],stats["converted"],
              stats["forced"],max(r["peak"] for r in samples),
              round((stats["old_bits"]-stats["new_bits"])/8,2),sum(delta),sum(x>0 for x in delta),sum(x<0 for x in delta))
print("group mode commands explicit eligible converted forced max_states extra_bytes_saved actual_bytes_saved wins losses")
for group in groups:summarize(group,[r for r in rows if r["set"]==group])
for route in (74,77,243):summarize(route,[r for r in rows if r["route"]==route])
summarize("total",rows)
