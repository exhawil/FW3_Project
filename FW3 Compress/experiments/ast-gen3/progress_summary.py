"""Recheck R26-R35 experiments. Preserve negative results and arm order."""
import csv,sys
from statistics import median
from pathlib import Path
root=Path(__file__).parent/'results'
def folder(n):return root/f'desktop-r{n}'
def load(f):
    with f.open(encoding='utf-8-sig') as stream:
        return list(csv.DictReader(stream))
def by(rows,k,v,rounds=4):
    series=[t for t in rows if int(t[k])==v]
    assert [int(t['trial']) for t in series]==list(range(-1,rounds))
    assert len({(t['bytes'],t.get('wire')) for t in series})==1
    return series[1:]
def changes(a,b,key):
    scale=1048576 if key.endswith('peak') else 1
    x,y=([float(t[key])/scale for t in run] for run in (a,b))
    assert min(x+y)>0
    pct=[(j/i-1)*100 for i,j in zip(x,y)]
    return [round(median(x),3),round(median(y),3),round(median(pct),2),sum(v<0 for v in pct)]
writer=csv.writer(sys.stdout,lineterminator='\n')
def report(v,f,arm,a,b):
    line=[v,f.stem,arm,a[0]['bytes'],b[0]['bytes']]
    for k in ('pack_ms','unpack_ms','pack_peak','unpack_peak'):
        line.extend(changes(a,b,k) if k in a[0] else ['']*4)
    writer.writerow(line)
writer.writerow(['rev','panel','policy','base_bytes','bytes']+
    [k+'_'+s for k in ('pack_ms','unpack_ms','pack_peak','unpack_peak') for s in ('base','candidate','paired_pct','wins')])
for v in (26,28,35,38):
    directory=folder(v)/'files' if v>=35 else folder(v)
    files=sorted(directory.glob('*.csv'))
    assert len(files)==(4 if v>=35 else 2)
    for f in files:
        rows=load(f)
        assert [(int(r['trial']),int(r['arm'])) for r in rows]==[
            (t,k^(max(t,0)&1)) for t in range(-1,4) for k in (0,1)]
        a,b=(by(rows,'arm',i) for i in (0,1))
        assert a[0]['bytes']==by(load(folder(25)/f.name),'arm',1)[0]['bytes']
        if v<35:assert a[0]['bytes']==b[0]['bytes']
        report(v,f,'file',a,b)
for v in range(29,39):
    for f in sorted(folder(v).glob('*.csv')):
        rows=load(f)
        policies={35:[9,11],36:[9,11,13,14,15],37:[9,11,13,14,15],38:[9,15]}.get(v,[9,10,11,12])
        rounds=5 if v in (36,37) else 4
        assert [int(r['policy']) for r in rows]==[
            policies[(max(t,0)+i)%len(policies)] for t in range(-1,rounds) for i in range(len(policies))]
        ref=by(load(folder(20)/f.name),'policy',9)
        a=by(rows,'policy',9,rounds)
        assert all(t['source']==ref[0]['source'] for t in rows)
        assert a[0]['wire']==ref[0]['wire'] and a[0]['bytes']==ref[0]['bytes']
        for mode in policies[1:]:
            b=by(rows,'policy',mode,rounds)
            if v==37:
                assert b[0]['wire']==by(load(folder(36)/f.name),'policy',mode,5)[0]['wire']
            report(v,f,mode,a,b)
