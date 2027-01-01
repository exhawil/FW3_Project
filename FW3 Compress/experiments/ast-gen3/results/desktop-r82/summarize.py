from pathlib import Path
import csv,sys
from statistics import median
d=Path(sys.argv[1])
def get(file):
 with file.open() as f:return list(csv.DictReader(f))
for p in sorted(d.glob('counts-*.csv')):
 a=get(p)
 print(p.stem)
 for j in [0,1,2]:
    subset=[r for r in a if int(r['continuation'])==j or j==2]
    for kind in ['miss','recent','table']:
        rows=[r for r in subset if ['miss','recent','table','table'][int(r['result'])]==kind]
        total=lambda k:sum(int(r[k]) for r in rows)
        n=total('probes')
        print(j,kind,n,'raw ticks %.2f reference %.2f avg length %.2f'%(total('ticks')/total('samples'),total('baseline')/total('samples'),total('bytes')/n))
for p in sorted(d.glob('0*.csv')):
 a=get(p)
 assert len({r['source'] for r in a})==1
 order=[int('reverse' in d.name),int('reverse' not in d.name)]
 for i in order:
    arm=[r for r in a if int(r['arm'])==i]
    assert len({(r['wire'],r['bytes']) for r in arm})==1
    assert [int(r['trial']) for r in arm]==list(range(-1,len(arm)-1))
 sizes=[int(next(r['bytes'] for r in a if int(r['arm'])==i)) for i in order]
 if sizes[0]!=sizes[1]:
    assert '--per-arm' in sys.argv
    print('bytes',sizes[0],sizes[1],sizes[1]-sizes[0])
 a=[r for r in a if int(r['trial'])>=0]
 if not a:continue
 print(p.stem,a[0]['bytes'])
 for k in ('pack_ms','unpack_ms','cycles'):
    x,y=[[float(r[k]) for r in a if int(r['arm'])==n] for n in [int('reverse' in d.name),int('reverse' not in d.name)]]
    if not x[0]:continue
    assert len(x)==len(y)
    print(k,'%.3f %.3f %+.3f'%(median(x),median(y),100*median(b/a-1 for a,b in zip(x,y))),sum(b<a for a,b in zip(x,y)),len(x))
