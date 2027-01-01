"""Summarize paired file benchmark logs and check byte counts across runs."""
import csv
from pathlib import Path
from statistics import median
import sys

root=Path(__file__).parent/'results'
writer=csv.writer(sys.stdout,lineterminator='\n')
metrics=['pack_ms','unpack_ms','pack_peak','unpack_peak']
def append_stats(line,rows):
    for key in metrics:
        scale=1048576 if key.endswith('_peak') else 1
        x,y=([float(r[key])/scale for r in rows if r['trial']!='-1' and r['arm']==arm]
             for arm in ('0','1'))
        assert min(x+y)>0
        pct=[(b/a-1)*100 for a,b in zip(x,y)]
        line.extend([round(median(x),3),round(median(y),3),round(median(pct),2),sum(v<0 for v in pct)])

if sys.argv[1:]==['r22']:
    writer.writerow(['control','candidate','set','before_bytes','after_bytes']+
        [f'{m}_{stat}' for m in metrics for stat in ('before','after','paired_pct','wins')])
    sizes={}
    for control,version,files in [
            ('r17','r20',{'02-medium':'file.txt'}),
            ('r20','r21',{'02-medium':'02-medium.csv'}),
            ('r20','r22',{'02-medium':'screen/02-medium.csv','04-random':'screen/04-random.csv'}),
            ('r17','r22',{p:p+'.csv' for p in ('01-easy','02-medium','03-hard','04-random')})]:
        for panel,name in files.items():
            with (root/('desktop-'+version)/name).open(encoding='utf-8-sig') as stream:
                rows=list(csv.DictReader(stream))
            assert [(int(r['trial']),int(r['arm'])) for r in rows]==[
                (t,k^(max(t,0)&1)) for t in range(-1,4) for k in (0,1)]
            for row in rows:
                key=(panel,(control,version)[int(row['arm'])])
                assert sizes.setdefault(key,int(row['bytes']))==int(row['bytes'])
            line=[control,version,panel,sizes[panel,control],sizes[panel,version]]
            if control=='r20':
                assert line[3]==line[4]
            append_stats(line,rows)
            writer.writerow(line)
    sys.exit(0)
writer.writerow(['version','set','bytes']+
    [f'{m}_{stat}' for m in metrics for stat in ('r13','candidate','paired_pct','wins')])
sizes={}
for version in ['r14','r15','r16','r17','r17-final']:
    folder=root/('desktop-'+version)
    expected={'02-medium'}
    if version=='r15':
        expected.add('04-random')
    if version=='r17-final':
        expected.update(['01-easy','03-hard','04-random'])
    files=sorted(folder.glob('*.csv'))
    assert {f.stem for f in files}==expected
    for f in files:
        with f.open(encoding='utf-8-sig') as stream:
            rows=list(csv.DictReader(stream))
        assert [(int(r['trial']),int(r['arm'])) for r in rows]==[
            (t,k^(max(t,0)&1)) for t in range(-1,4) for k in (0,1)]
        for row in rows:
            assert sizes.setdefault(f.stem,int(row['bytes']))==int(row['bytes'])
        line=[version,f.stem,sizes[f.stem]]
        append_stats(line,rows)
        writer.writerow(line)
assert sizes['02-medium']==226857889
