"""Check desktop file trials. Compare paired times and separate medians."""
from pathlib import Path
from statistics import median
import csv

root=Path(__file__).parent/'results'
print('input,control,candidate,bytes_before,bytes_after,pack_before_ms,pack_after_ms,unpack_before_ms,unpack_after_ms,paired_pack_pct,paired_unpack_pct,pack_wins,unpack_wins')
seen={}
sizes={}
for rev,name,size,base,candidate in [(11,'pairs',200,6,11),(12,'reuse',610,11,12),
                                      (12,'full',610,6,12),(12,'single',200,6,12),
                                      (13,'reuse',610,12,13),(13,'full',610,6,13),
                                      (13,'single',200,6,13)]:
    with (root/f'desktop-r{rev}'/f'{name}.txt').open(encoding='utf-8-sig') as f:
        rows=list(csv.DictReader(f))
    assert len(rows)==10
    for row in rows:
        assert seen.setdefault(size,row['source_hash'])==row['source_hash']
        key=size,(base,candidate)[int(row['arm'])]
        assert sizes.setdefault(key,int(row['bytes']))==int(row['bytes'])
    def arm(idx):
        r=[row for row in rows if int(row['arm'])==idx]
        assert [int(row['trial']) for row in r]==[-1,0,1,2,3]
        return r[1:]
    def times(field):
        a,b=([float(row[field]) for row in arm(i)] for i in (0,1))
        rel=[(y/x-1)*100 for x,y in zip(a,b)]
        return round(median(a),3),round(median(b),3),round(median(rel),2),sum(r<0 for r in rel)
    p,u=times('pack_ms'),times('unpack_ms')
    print(size,base,candidate,sizes[size,base],sizes[size,candidate],*p[:2],*u[:2],p[2],u[2],p[3],u[3],sep=',')
for size in (200,610):
    assert sizes[size,11]==sizes[size,12]==sizes[size,13]
