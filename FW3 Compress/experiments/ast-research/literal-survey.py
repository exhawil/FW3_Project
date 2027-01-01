import csv,sys
from pathlib import Path
path=Path(sys.argv[1])
with path.open() as f:rows=list(csv.DictReader(f))
with (path.parent/'1190.csv').open() as f:gold=[r for r in csv.DictReader(f) if r['mode']=='0']
assert len(rows)==len(gold)==584
fields=list(rows[0])[12:]
for r,g in zip(rows,gold):
    assert all(r[k]==g[k] for k in ('set','frame','raw','route','packed'))
    assert int(r['literals'])+int(r['matched'])<=int(r['raw'])
    assert 0<=int(r['equal'])<=int(r['closeBytes'])<=int(r['valid'])<=int(r['literals'])
    assert all(0<=float(r[k])<=int(r['literals']) for k in fields)
def report(key,s):
    def total(k):return sum(float(r[k]) for r in s)
    print(key,'literals valid equal close',*(int(total(k)) for k in ('literals','valid','equal','closeBytes')))
    print('est. bytes saved',*(round(total('plain')-total(k)) for k in fields[1:]))
print(*fields[1:])
for key in ('01-easy','02-medium','03-hard','74','77','243'):
    report(key,[r for r in rows if key in (r['set'],r['route'])])
report('all',rows)
