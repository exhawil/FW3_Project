"""Run from the R41 result folder after collecting the desktop file pairs."""
from pathlib import Path
import csv
import sys
from statistics import median as m
root=Path(__file__).resolve().parent.parent
def load(path):
    with path.open(encoding="utf-8-sig") as f:return list(csv.DictReader(f))
writer=csv.writer(sys.stdout,lineterminator='\n')
metrics=['pack_ms','unpack_ms','pack_peak','unpack_peak']
writer.writerow(['control','candidate','panel','before_bytes','after_bytes']+
    [k+'_'+s for k in metrics for s in ('before','after','paired_pct','wins')])
for rev in (39,40,41):
    for final in ([False,True] if rev==41 else [False]):
        folder=root/f'desktop-r{rev}'
        if final:folder/='final'
        files=sorted(folder.glob('*.csv'))
        assert {p.stem for p in files}==({'01-easy','02-medium','03-hard','04-random'} if final else {'02-medium'})
        for f in files:
            a=load(f)
            assert [(int(t['trial']),int(t['arm'])) for t in a]==[(i,x^(max(i,0)%2)) for i in range(-1,4) for x in range(2)]
            sizes=[r['bytes'] for r in load(root/'desktop-r38'/'files'/f.name)[:2]]
            assert all(t['bytes']==sizes[int(t['arm']) if final else 1] for t in a)
            row=[25 if final else 38,rev,f.stem,a[0]['bytes'],a[1]['bytes']]
            for k in metrics:
                scale=1048576 if k.endswith('peak') else 1
                x,y=([float(t[k])/scale for t in a[2:] if t['arm']==i] for i in '01')
                assert min(x+y)>0
                pct=[100*(j/i-1) for i,j in zip(x,y)]
                row.extend((round(m(x),3),round(m(y),3),round(m(pct),2),sum(p<0 for p in pct)))
            writer.writerow(row)
