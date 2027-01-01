import csv,sys
from pathlib import Path
from statistics import median

with Path(sys.argv[1]).open(newline="") as f:
    rows=[{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
assert {r['file'] for r in rows}==set(range(19))
for i in range(19):
    seq=[r for r in rows if r['file']==i]
    assert [r["block"] for r in seq]==list(range(len(seq)))
    assert all(0<r['raw']<=4194304 for r in seq)
    assert all(r["raw"]==4194304 for r in seq[:-1])
    for r in seq:
        if not r['active']:assert len({r[k] for k in ('base','filter','longer','sparser','both')})==1
    def total(k):return sum(r[k] for r in seq)
    print(i,total('base'),*[total(k)-total('base') for k in ('filter','longer','sparser','both')],
          sum(r['active']!=0 for r in seq),*[total(k) for k in ('operands','rip','near','disp_hits','target_hits')])
assert sum(r['raw'] for r in rows if r['file']>=8)==600000000
