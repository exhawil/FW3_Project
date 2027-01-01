import csv,sys
from pathlib import Path
for f in Path(sys.argv[1]).glob('counts-*.csv'):
    with f.open() as fp:rows=list(csv.reader(fp))
    if rows[0][0]=='route':continue
    assert len(rows)==25 and rows[0][0]=='policy'
    with f.open('w',newline='') as fp:
        out=csv.writer(fp,lineterminator='\n')
        out.writerow('route,continuation,kind,miss,one,three,four,five,overlap,bytes,dist'.split(','))
        out.writerows(rows[1:])
