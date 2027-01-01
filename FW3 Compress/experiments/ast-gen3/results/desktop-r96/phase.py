import csv,statistics,sys
from pathlib import Path
path=Path(sys.argv[1])
rows=[r for r in csv.DictReader((path/'times.csv').open()) if int(r['round'])>=0]
assert len({(r['tiles'],r['bytes']) for r in rows})==1
print(rows[0]['tiles'],'active tiles,',rows[0]['bytes'],'input bytes')
for x in (0,2):
    print(['transform','transform and digest'][x//2])
    for k in ('ms','cycles'):
        a,b=[[float(r[k]) for r in rows if int(r['method'])==j] for j in (x,x+1)]
        assert len(a)==len(b)==10
        print(k,'%.3f %.3f %+.3f%%'%(statistics.median(a),statistics.median(b),100*statistics.median(y/z-1 for z,y in zip(a,b))),sum(y<z for z,y in zip(a,b)))
