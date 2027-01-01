import csv,sys
from pathlib import Path
from statistics import median as m
data=[r for r in csv.DictReader((Path(sys.argv[1])/'03-hard.csv').open()) if int(r['trial'])>=0]
assert len(data)==8
for k in ('pack_ms','unpack_ms','pack_peak','unpack_peak','bytes'):
 scale=1048576 if 'peak' in k else 1
 a,b=[[float(r[k])/scale for r in data if r['arm']==j] for j in '01']
 print(k,round(m(a),3),round(m(b),3),round(100*m(y/x-1 for x,y in zip(a,b)),3),sum(y<x for x,y in zip(a,b)))
