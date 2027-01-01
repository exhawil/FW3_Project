import csv,sys
from statistics import median
from pathlib import Path

path=Path(sys.argv[1])
def rows(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
files=rows(path.with_name('hold1850.csv'))
hashes={f['sha256'] for f in files}
assert files and len(hashes)==len(files)
for p in path.parent.glob('hold*.csv'):
    if p.stem[4:].isdigit() and int(p.stem[4:])<1850:
        assert not hashes.intersection(r.get('sha256') for r in rows(p))
data=[{k:int(v) for k,v in r.items()} for r in rows(path)]
assert len(data)==21*len(files)
order=[(0,1,2),(1,2,0),(2,0,1),(2,1,0),(1,0,2),(0,2,1)]
records=[]
for i,meta in enumerate(files):
    part=data[21*i:21*i+21]
    r=part[0]
    assert 0<=r['set']<=3 and r['raw']==int(meta['bytes']) and r['packed']>0
    assert all(a['frame']==i and all(r[k]==a[k] for k in ('set','raw','packed')) for a in part)
    assert [(a['pass'],a['pos'],a['mode']) for a in part]==[
        (t,pos,m) for t in range(-1,6) for pos,m in enumerate(order[(i+t+1)%6])]
    for field in ('enc','dec','ec','dc'):
        vals=[median(a[field] for a in part if a['mode']==m and a['pass']>=0) for m in range(3)]
        assert min(vals)>0
        r[field]=vals
    records.append(r)
for g in (-1,0,1,2,3):
    selected=[r for r in records if g in (-1,r['set'])]
    if not selected:continue
    print(g,len(selected),sum(r['raw'] for r in selected),sum(r['packed'] for r in selected))
    for k in ('enc','dec','ec','dc'):
        sums=[sum(r[k][m] for r in selected)/1e6 for m in range(3)]
        print(k,*[round(v,3) for v in sums],*[round(100*(v/sums[0]-1),3) for v in sums[1:]],
              *[sum(r[k][m]<r[k][0] for r in selected) for m in (1,2)])
