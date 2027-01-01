# Validate and partition wall time in a complete parallel batch.
import csv,sys
from collections import defaultdict
from statistics import median
from pathlib import Path
def metric(g):
    assert len(g)==len(set(int(r['frame']) for r in g))
    assert all(float(r['wall'])==float(g[0]['wall']) for r in g)
    ends=[0.0]*20
    elapsed=cycles=migrate=0
    for r in sorted(g,key=lambda r:float(r['start'])):
        j=int(r['worker'])
        start,stop=float(r['start']),float(r['stop'])
        assert ends[j]<=start<stop<=float(r['wall'])
        ends[j]=stop
        elapsed+=stop-start
        cycles+=int(r['cycles'])
        migrate+=r['cpu']!=r['end_cpu']
    wall=float(g[0]['wall'])
    width=14 if len(g) and 'set' not in g[0] and int(g[0]['mode'])&4 else 20
    if g[0]['layout'].startswith('w') and g[0]['layout'][1:].isdigit():width=int(g[0]['layout'][1:])
    assert not any(ends[width:])
    start=[min((float(r['start']) for r in g if int(r['worker'])==j),default=wall) for j in range(width)]
    return (wall,elapsed/width,wall-elapsed/width,max(ends)-median(ends[:width]),wall-max(ends),cycles/1e6,
            migrate,float(g[0]['plan']),sum(start)/width,max(start),sum(wall-x for x in ends[:width] if x)/width)
def report(g):
    return ' '.join(str(round(median(v),4)) for v in zip(*g))
if __name__=='__main__':
    for file in sys.argv[1:]:
        groups=defaultdict(list)
        with Path(file).open(encoding='utf-8-sig') as f:
            for r in csv.DictReader(f):
                if r['layout']=='parallel' and r['op']=='d' and int(r['trial'])>=0:
                    groups[int(r['set']),int(r['codec']),int(r['trial'])].append(r)
        print('set id wall busy slack tail barrier Mcycles migrate plan avgStart lastStart drain')
        for s,c in sorted(set(k[:2] for k in groups)):
            runs=[groups[s,c,t] for t in range(6)]
            assert all(len(g)==146 for g in runs)
            print(s,c,report([metric(g) for g in runs]))
