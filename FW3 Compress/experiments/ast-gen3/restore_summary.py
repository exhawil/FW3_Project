"""Verify and summarize paired single-file runs starting from R22."""
import csv
import sys
from pathlib import Path
from statistics import median

root=Path(__file__).parent/'results'
metrics=['pack_ms','unpack_ms','pack_peak','unpack_peak']
writer=csv.writer(sys.stdout,lineterminator='\n')
writer.writerow(['control','candidate','panel','bytes']+
    [f'{k}_{s}' for k in metrics for s in ('before','after','paired_pct','wins')])
panels=['01-easy','02-medium','03-hard','04-random']
for left,right,path,names in [
    (22,22,'desktop-r23/noise',panels),
    (22,23,'desktop-r23',panels[1::2]),
    (23,24,'desktop-r24',[panels[i] for i in (0,1,3)]),
    (22,25,'desktop-r25',panels)]:
    for name in names:
        with (root/path/(name+'.csv')).open(encoding='utf-8-sig') as src:
            rows=list(csv.DictReader(src))
        with (root/'desktop-r22'/(name+'.csv')).open(encoding='utf-8-sig') as src:
            size=next(r['bytes'] for r in csv.DictReader(src) if r['arm']=='1')
        assert [(int(r['trial']),int(r['arm'])) for r in rows]==[
            (t,k^(max(t,0)&1)) for t in range(-1,4) for k in (0,1)]
        assert all(r['bytes']==size for r in rows)
        line=[left,right,name,size]
        for key in metrics:
            scale=1048576 if key.endswith('_peak') else 1
            a,b=([float(r[key])/scale for r in rows if r['trial']!='-1' and r['arm']==arm] for arm in '01')
            assert min(a+b)>0
            pct=[(y/x-1)*100 for x,y in zip(a,b)]
            line.extend([round(median(a),3),round(median(b),3),round(median(pct),2),sum(p<0 for p in pct)])
        writer.writerow(line)
