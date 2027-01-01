import csv,sys
from pathlib import Path
for f in sorted(Path(sys.argv[1]).glob('counts-*.csv')):
    rows=list(csv.reader(f.open()))
    assert len(rows)==25 and rows[0][0] in ('route','policy')
    with f.open('w',newline='') as fp:
        out=csv.writer(fp,lineterminator='\n')
        out.writerow('route,reserved,kind,probes,hits,bytes,conflicts,blocked,freeBytes,gap0,gap1'.split(','))
        out.writerows(rows[1:])
    print(f.stem, 'probes hits bytes conflicts blocked freeBytes')
    for i in range(4):
        print(i,*[sum(int(row[j]) for row in rows[1+i::8]) for j in range(3,9)])
