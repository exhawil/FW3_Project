"""Review overlapping alternatives without mixing in timing data."""
import csv,sys
from pathlib import Path
from collections import Counter,defaultdict
path=Path(sys.argv[1])
base={}
with (path.parent/'1181.csv').open() as f:
    for r in csv.DictReader(f):
        if r['mode']=='573' and r['trial']=='0':
            base[r['set'],int(r['block'])]=int(r['bytes'])
rows=defaultdict(Counter)
seen=set()
frames={}
with path.open() as f:
    for row in csv.DictReader(f):
        s=row.pop('set')
        d={k:int(v) for k,v in row.items()}
        frame=s,d.pop('block')
        route=d.pop('route')
        assert route in (151,243) and d.pop('bytes')==base[frame]
        assert frames.setdefault(frame,route)==route
        run,dist,lane=[d.pop(k) for k in ('run','dist','lane')]
        assert (frame,run,dist,lane) not in seen
        seen.add((frame,run,dist,lane))
        assert d['direct']>=d['hit']>=d['longer']>=d['merges']
        assert d['hit']>=d['partial']+d['clear'] and d['clear']>=d['merges']+d['offsetWins']
        for k in [(route,run,-1,lane),(route,run,dist,lane),(route,-1,-1,lane),(-1,-1,-1,lane)]:
            rows[k].update(d)
assert len(frames)==22 and seen=={(f,j,k,i) for f in frames for j in range(4) for k in range(3) for i in range(7)}
print(Counter(frames.values()))
print("route run dist lane | direct matched offset hit longer reach clear merges partial bits offsetWins")
for k,r in sorted(rows.items()):
    if (k[2]==-1 and (k[1] in (-1,0) or k[3]==0)) or (k[1]==0 and k[3]==0):
        print(*k,"|",*r.values())
