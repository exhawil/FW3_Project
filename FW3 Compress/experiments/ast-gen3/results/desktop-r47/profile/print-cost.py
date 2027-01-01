from pathlib import Path
import csv,sys
from statistics import median
print('panel,group,links,wire,read,plan,search,encode,wait_writer,wait_reader,loop,commit,end')
for f in sorted(Path(sys.argv[1]).glob('*-cost.csv')):
    r=list(csv.reader(f.open()))
    assert len(r)==24
    for i in range(8):
        a=r[i::8]
        assert len({tuple(t[:4]) for t in a})==1
        print(f.stem[:2],i,*a[0][2:4],*[round(median(map(float,c)),3) for c in list(zip(*a))[4:]],sep=',')
