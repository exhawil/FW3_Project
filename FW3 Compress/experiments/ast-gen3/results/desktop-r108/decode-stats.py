import csv
from pathlib import Path
from statistics import median
p = Path(__file__).parent / "decode" / "05-dll.csv"
rows = list(csv.DictReader(p.open()))
assert len(rows)==34 and {int(r['bytes']) for r in rows}=={216092148}
assert [(int(r['trial']),int(r['arm'])) for r in rows]==[(i,k^(max(i,0)&1)) for i in range(-1,16) for k in range(2)]
for key in ('unpack_ms','unpack_peak','cpu_ms','read'):
    units = 1048576 if key=='unpack_peak' else 1
    x,y=([float(r[key])/units for r in rows[2:] if int(r['arm'])==a] for a in (0,1))
    d=[100*(b/a-1) for a,b in zip(x,y)]
    print(key, 'R107 %.3f R112 %.3f median change %+.3f%% wins %d/16'%(median(x),median(y),median(d),sum(v<0 for v in d)))
    print('R107 first %+.3f%% R112 first %+.3f%%'%(median(d[::2]),median(d[1::2])))
