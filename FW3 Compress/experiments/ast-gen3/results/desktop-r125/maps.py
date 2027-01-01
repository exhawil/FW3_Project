from pathlib import Path
from statistics import median
import csv,sys
p=Path(sys.argv[1])
for f in sorted(p.glob('0*.csv')):
    data=list(csv.DictReader(f.open()))
    assert len(data)==39 and len({r['check'] for r in data})==1
    print(f.stem,data[0]['maps'])
    rows=[]
    for i in range(3):
        x=[float(r['ms']) for r in data if int(r['mode'])==i and int(r['trial'])>=0]
        assert len(x)==12
        rows.append(x)
        print(i,'%.4f %+.2f%%'%(median(x),100*median(b/a-1 for a,b in zip(rows[0],x))))
