"""Recompute the repeat and bisection screens, excluding partial frames in the tree."""
import csv
from pathlib import Path

root=Path(__file__).resolve().parent/'desktop-r57'
def load(p):
    with p.open(encoding='utf-8-sig') as fp:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(fp)]

for p in sorted((root/'removal').glob("*.csv")):
    rows=load(p)
    for gap in (4096,131072):
        a=[t for t in rows if t['gap']==gap]
        for t in a:
            assert t['estimated']==32+12*t['count']+min(t['body'],t['n']-t['removed'])
        print(p.stem,"repeat",gap,len(a),sum(t['base']-t['estimated'] for t in a))

for p in sorted((root/'tree').glob("*.csv")):
    rows=load(p)
    nodes={(t['id'],t['off'],t['n']):t for t in rows}
    def children(q):
        i,a,n=q['id'],q['off'],q['n']
        h=n//2
        return (nodes[i,a,h],nodes[i,a+h,n-h]) if (i,a,h) in nodes else ()
    def cost(q):
        return min(q['body'],q['n'])+8
    def best(q):
        return min(cost(q),sum(map(best,children(q)))) if children(q) else cost(q)
    frames=[t for t in rows if t['n']==4194304]
    assert len(frames)==145 and len(rows)==9150
    def delta(q):
        return cost(q)-sum(map(cost,children(q)))-20
    changed=[t for t in frames if t['skew']<8192<=max(c['skew'] for c in children(t))]
    print(p.stem,"model",sum(max(0,cost(t)-best(t)-20) for t in frames),
          "halves",sum(max(0,delta(t)) for t in frames),
          "routing",len(changed),sum(map(delta,changed)),sum(delta(t)<0 for t in changed))
