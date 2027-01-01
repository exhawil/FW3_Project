import csv,sys
from statistics import median
from pathlib import Path
from collections import defaultdict
path=Path(sys.argv[1])
def read(p):
    with p.open(encoding="utf-8-sig") as f:
        return list(csv.DictReader(f))
data=read(path)
key=lambda r:(int(r['file']),int(r['frame']))
if path.stem=='1740':
    manifest=read(path.with_name('hold1740.csv'))
    hashes={r['sha256'] for r in manifest}
    assert len(hashes)==len(manifest)>0
    for p in path.parent.glob('hold*.csv'):
        if p.stem[4:].isdigit() and int(p.stem[4:])<1740:
            assert not hashes.intersection(r.get('sha256') for r in read(p))
    prior={key(r):r for r in data if r['mode']=='0' and r['trial']=='0'}
    expected={}
    for i,row in enumerate(manifest):
        size=int(row['bytes'])
        for j in range((size+4194303)//4194304):expected[i,j]=min(4194304,size-4194304*j)
    assert expected=={k:int(r['raw']) for k,r in prior.items()}
    print(len(manifest),sum(expected.values()))
else:
    prior={key(r):r for r in read(path.with_name(str(int(path.stem)-20)+'.csv')) if r['mode']=='1' and r['trial']=='0'}
groups=defaultdict(list)
for r in data:
    groups[key(r)].append(r)
assert groups.keys()==prior.keys()
deltas=[]
totals=[0]*6
for k,v in groups.items():
    assert len(v)==14
    assert [(int(r['trial']),int(r['mode'])) for r in v]==[(t,2*((m+sum(k)+t+1)%2)) for t in range(-1,6) for m in (0,1)]
    assert all(r[f]==prior[k][f] for r in v for f in ('raw','votes','tag'))
    sizes=[]
    for i in range(2):
        arm=[r for r in v if int(r['mode'])==2*i]
        assert len({r['packed'] for r in arm})==1
        sizes.append(int(arm[0]['packed']))
        totals[i]+=sizes[i]
        for j,f in enumerate(('enc','dec')):
            totals[2+2*i+j]+=median(float(r[f]) for r in arm[1:])/1000
    assert sizes[0]==int(prior[k]['packed'])
    deltas.append(sizes[1]-sizes[0])
print(path.stem,len(groups),sum(deltas),sum(x<0 for x in deltas),sum(x>0 for x in deltas),min(deltas),max(deltas),*[round(x,3) for x in totals])
