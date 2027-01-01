import csv,sys
from collections import Counter
with open(sys.argv[1],encoding='utf-8-sig') as f:
    a=[{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
it=iter(a)
for family in range(4):
    for step in (1,2,3,4,6,7,8,13,127,257,65537):
        for n in (4095,4096,4097,16383,16384,65537,131070,131071,131072,131073,131074,262143,262145,4194304):
            for side in range(2):
                r=next(it)
                assert (family,step,n,side)==tuple(r[k] for k in ('family','step','size','side'))
                assert 10<=r['packed']<=4718592
                if not side:ref=r
                assert all(r[k]==ref[k] for k in ('tag','packed'))
assert next(it,None) is None
print(len(a),sum(r['size'] for r in a),Counter(r['tag'] for r in a))
for family in range(4):
    assert any(r['tag'] in (238,239) for r in a if r['family']==family)
