from pathlib import Path
import csv
from statistics import median
root=Path(__file__).parent
def report(name,paths):
    pairs=[]
    for folder in paths.split():
        p=root/folder/name
        if not p.exists():continue
        with p.open() as f:rows=list(csv.DictReader(f))
        assert len(rows)==10 and len({r['bytes'] for r in rows})==1
        for t in range(-1,4):
            pair=sorted([r for r in rows if int(r['trial'])==t],key=lambda r:r['arm'],reverse='reverse' in folder)
            assert sorted(r['arm'] for r in pair)==['0','1']
            if t>=0:pairs.append(pair)
    assert len({r['bytes'] for pair in pairs for r in pair})==1
    print(name,len(pairs),pairs[0][0]['bytes'])
    for key in ['pack_ms','unpack_ms','pack_peak','unpack_peak']:
        factor=1048576 if key.endswith('peak') else 1
        a,b=zip(*[(float(x[key])/factor,float(y[key])/factor) for x,y in pairs])
        print(key,'%.3f %.3f %+.3f%%'%(median(a),median(b),100*median(y/x-1 for x,y in zip(a,b))),sum(y<x for x,y in zip(a,b)))
for candidate,folders in [
    ('R110','align align-reverse align-confirm'),
    ('R112','order order-reverse order-more order-more-reverse clean'),
    ('R113','late late-reverse late-more')]:
    print(candidate)
    for name in ['01-easy','02-medium','03-hard','04-random','05-dll']:
        if candidate!='R110' or name in ('02-medium','05-dll'):report(name+'.csv',folders)
