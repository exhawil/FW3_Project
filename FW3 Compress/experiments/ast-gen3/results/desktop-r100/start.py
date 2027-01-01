from pathlib import Path
import csv
from statistics import median
root=Path(__file__).resolve().parent
for p in sorted([*root.glob('*/start.csv'),*root.glob('short/short-*.csv')]):
    print(p.parent.name,p.name)
    with p.open() as f: rows=list(csv.DictReader(f))
    time='trial' if 'trial' in rows[0] else 'pair'
    data={int(r[time]):{} for r in rows if int(r[time])>=0}
    for r in rows:
        pair=int(r[time])
        if pair<0: continue
        data[pair][int(r['arm'])]=r
    assert len(data)==(40 if time=='pair' else 24)
    if time=='trial':
        assert len({r['bytes'] for r in rows})==1
        print(rows[0]['bytes'],'bytes')
    for key in (['load_ns','unload_ns'] if time=='pair' else ['pack_ms','unpack_ms']):
        pairs=[(float(x[0][key]),float(x[1][key])) for x in data.values()]
        print(key,*[round(median(col),5) for col in zip(*pairs)],
              round(median(100*(y/x-1) for x,y in pairs),3),sum(x>y for x,y in pairs),len(pairs))
