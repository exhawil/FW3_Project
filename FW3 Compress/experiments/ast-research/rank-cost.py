import csv,sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
with path.open() as f:rows=[{k:(v if k=="set" else float(v) if k.endswith("_us") else int(v)) for k,v in r.items()} for r in csv.DictReader(f)]
with (path.parent/'1181.csv').open() as f:
    ref={(r['set'],int(r['block'])):int(r['bytes']) for r in csv.DictReader(f) if r['mode']=='573' and r['trial']=='0'}
groups={}
for r in rows:
    k=r["set"],r["frame"]
    groups.setdefault(k,[]).append(r)
    if r['mode']<5:assert r['packed']==ref[k]
    assert abs(r['setup_us']+r['decode_us']-r['total_us'])<.01
assert set(groups)=={(s,i) for s in ('01-easy','02-medium','03-hard') for i in (range(16) if s!='03-hard' else (4,5,7))}
for k,rs in groups.items():
    assert [(r['trial'],r['mode']) for r in rs]==[(t,(k[1]+j+t+1)%7) for t in range(-1,7) for j in range(7)]
    assert len({r['route'] for r in rs})==1
    assert len({r['packed'] for r in rs if r['mode']>=5})==1
for name in ('01-easy','02-medium','03-hard','all'):
    blocks=[rs for (s,i),rs in groups.items() if name in (s,'all')]
    print(name,len(blocks),'mode setup decode total ms')
    for m in range(7):
        print(m,*(round(sum(median(r[key] for r in rs if r["mode"]==m and r["trial"]>=0) for rs in blocks)/1000,3)
                  for key in ("setup_us","decode_us","total_us")))
