"""Summarize verified frames, using bytes as the common accounting unit."""
import csv
import sys
from collections import defaultdict, Counter
from pathlib import Path

def read(path):
    rows=defaultdict(dict)
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            name=r.pop("set")
            i=int(r.pop("block"))
            mode=int(r.pop("mode"))
            v=Counter({k:int(x) for k,x in r.items()})
            v["matches"]=v["raw"]-v["literals"]-v["opaque"]
            v["saved_match"]=v["matches"]-v["commands"]
            v["saved_lit"]=v["literals"]-v["coded_literals"]
            v["saved_opaque"]=v["opaque"]-v["opaque_size"]
            assert v["matches"]>=0 and v["stored"]<=v["literals"]
            assert v["bytes"]==v["raw"]-v["saved_match"]-v["saved_lit"]-v["saved_opaque"]+v["metadata"]
            assert i not in rows[name,mode]
            rows[name,mode][i]=v
    return rows

if __name__=="__main__":
    path=Path(sys.argv[1])
    rows=read(path)
    with open(path.parent/"1088"/"one.csv",newline="") as f:
        original={(r["set"],int(r["mode"])):int(r["bytes"]) for r in csv.DictReader(f)}
    assert len(rows)==16
    print("set mode bytes matches commands net_match net_lit metadata stored opaque refs")
    for (name,mode),blocks in sorted(rows.items()):
        assert blocks.keys()==set(range(146))
        a=Counter()
        for x in blocks.values():
            a.update(x)
        assert a["raw"]==610000000
        if mode!=80:
            assert a["bytes"]==original[name,mode]
        print(name,mode,*(a[k] for k in "bytes matches commands saved_match saved_lit metadata stored opaque refs".split()))
