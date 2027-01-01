import csv,sys
from pathlib import Path
from statistics import median as m
for p in sorted(Path(sys.argv[1]).glob("0*.csv")):
 data=[r for r in csv.DictReader(p.open()) if int(r['trial'])>=0]
 assert len(data)==8
 print(p.stem)
 for k in ('pack_ms','unpack_ms','pack_peak','unpack_peak','bytes'):
    scale=1048576 if 'peak' in k else 1
    a,b=[[float(r[k])/scale for r in data if r['arm']==j] for j in '01']
    assert len(a)==len(b)==4
    print(k,round(m(a),3),round(m(b),3),round(100*m(y/x-1 for x,y in zip(a,b)),3),sum(y<x for x,y in zip(a,b)))
