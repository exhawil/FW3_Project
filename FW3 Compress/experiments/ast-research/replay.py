"""Validate the frozen-position accounting and the corresponding timed frames."""
import csv
from pathlib import Path
import sys

root = Path(sys.argv[1])
with (root/'1131.csv').open() as f:
    rows = list(csv.DictReader(f))
groups = {}
found = {}
for row in rows:
    name = row.pop('set')
    r = {k:int(v) for k,v in row.items()}
    key = name,r['block']
    assert 0<=key[1]<16
    assert r['pairs']==r['hits']+r['misses']+r['repeats']
    assert max(r[k] for k in ('direct','two_way','larger'))<=r['possible']<=r['misses']
    assert r['lost']<=r['hits']
    if r['bits']==52:
        assert r['direct']==r['lost']==0
    block = found.setdefault(key,{})
    assert r['bits'] not in block
    block[r['bits']]=r
    counts = groups.setdefault((name,r['bits']),[0]*8)
    for i,k in enumerate(('hits','misses','possible','direct','two_way','larger','lost','repeats')):
        counts[i]+=r[k]
assert len([k for k in found if k[0]=='02-medium'])==16
for key, block in found.items():
    assert set(block)=={40,44,48,52}
    for k in ('pairs','hits','misses','repeats','bytes'):
        assert len({r[k] for r in block.values()})==1
    assert all(block[b]['possible']>=block[b+4]['possible'] for b in (40,44,48))
if (root/'1132.csv').exists():
    with (root/'1132.csv').open() as f:
        timed={(r['set'],int(r['block'])):int(r['bytes']) for r in csv.DictReader(f) if r['mode']=='278'}
    for key,block in found.items():
        assert block[52]['bytes']==timed[key]
print("blocks",len(found),"hits misses possible direct two_way larger lost repeats")
for (name,bits),counts in sorted(groups.items()):
    print(name,bits,*counts)
