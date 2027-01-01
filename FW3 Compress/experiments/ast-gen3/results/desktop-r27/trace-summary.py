"""Summarize trace runs. Wall times overlap. Worker totals are thread-ms."""
import csv, sys
from statistics import median
from pathlib import Path
root=Path(sys.argv[1])
def read(path):
    return [list(map(float,row)) for row in csv.reader(path.open())]
print('panel,links,startup,read,decode_phase,join,write_active,write_idle,tail,flush,end,gate_thread_ms,decode_thread_ms,finish_thread_ms')
for p in sorted(root.glob('*-g.csv')):
    g=read(p)
    w=read(p.with_name(p.name.replace('-g','-w')))
    assert len(g)==len(w)==24
    runs=[]
    for i in range(0,len(g),8):
        a=g[i:i+8]
        b=w[i:i+8]
        assert sum(row[1] for row in a)==610000000
        assert all(j[0]==k[0]==m+1 and j[6]<=j[7]<=j[8]<=j[9]<=k[1]<=k[2]<=k[3]<=k[4] for m,(j,k) in enumerate(zip(a,b)))
        runs.append([sum(r[2] for r in a),a[0][6],*[sum(r[t+1]-r[t] for r in a) for t in (6,7,8)],
            sum(x[2]-x[1] for x in b),sum(y[1]-x[2] for x,y in zip(b,b[1:])),
            b[-1][2]-b[-1][1],b[-1][4]-b[-1][3],b[-1][4],*[sum(x[t] for x in a) for t in (3,4,5)]])
    print(p.stem[:-2],*[round(median(x),3) for x in zip(*runs)],sep=',')
