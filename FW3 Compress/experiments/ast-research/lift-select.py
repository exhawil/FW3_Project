import csv,sys
from pathlib import Path
p=Path(sys.argv[1])
with (p.parent/'1201.csv').open() as f:ref={(r['set'],int(r['frame']),int(r['mode'])):r for r in csv.DictReader(f)}
groups={}
with p.open() as f:
    for x in csv.DictReader(f):
        r={k:v if k=='set' else float(v) if k.endswith('_us') else int(v) for k,v in x.items()}
        key=r['set'],r['frame']
        m=r['mode']
        assert r['used'] in (0,3,4)
        assert int(ref[key+(4,)]['raw'])==r['raw']
        assert r['seen']==int(ref[key+((4 if m else 0),)]['seen'])
        if m in (0,4) or (m<8 and r['used']):
            old=ref[key+((m if m in (0,4) else r['used']),)]
            for f in ('used','packed','prefix','splits'):assert r[f]==int(old[f])
        if not r['used']:assert r['packed']==int(ref[key+(0,)]['packed'])+int(bool(m))
        groups.setdefault(key,[]).append(r)
assert len(groups)==584
for (s,i),rs in groups.items():
    assert [r['mode'] for r in rs]==[0]+[4+(i+j)%7 for j in range(7)]
    by={r['mode']:r for r in rs}
    for m in (5,8):assert by[m]['used']>=by[m+1]['used']>=by[m+2]['used']
print('verified',sum(map(len,groups.values())))
for name in ('01-easy','02-medium','03-hard','04-random','all'):
    for m in [0]+list(range(4,11)):
        rows=[r for (s,i),rs in groups.items() if name in (s,'all') for r in rs if r['mode']==m]
        n=sum(r['packed'] for r in rows)
        if not m:base=n
        if name in ('02-medium','all') or m in (4,5,8):
            print(name,m,n,base-n,*(sum(r['used']==a for r in rows) for a in (3,4)),
                  sum(r['packed']<int(ref[r['set'],r['frame'],0]['packed']) for r in rows),
                  *(round(sum(r[k] for r in rows)/1000,2) for k in ('encode_us','decode_us')))
