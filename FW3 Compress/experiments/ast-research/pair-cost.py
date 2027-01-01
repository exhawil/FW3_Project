import csv,sys
from pathlib import Path
path=Path(sys.argv[1])
def read(file):
    with file.open() as f:
        for r in csv.DictReader(f):
            yield {k:v if k=='set' else float(v) if '.' in v else int(v) for k,v in r.items()}
ref={(r['set'],r['frame']):r for r in read(path.parent/'1191.csv')}
assert len(ref)==584
groups={}
for r in read(path):
    k=r["set"],r["frame"]
    old=ref[k]
    for f in ('route','raw','literals'):assert old[f]==r[f],(k,f,old[f],r[f])
    m=r["mode"]
    row=groups.setdefault(k,{})
    assert m not in row
    row[m]=r
    if m==0:assert r['packed']==old['packed'] and r['prefix']==0
    elif m==1:assert r['prefix']==4353
    else:assert 3<=r['prefix']<=3+4*(512 if m==2 else 4096) and r['prefix']%4==3
assert groups.keys()==ref.keys()
for k,row in groups.items():
    assert list(row)==[0]+([1+(k[1]+j)%3 for j in range(3)] if row[0]['literals'] else [])
    if len(row)==4:assert len({row[m]['train_us'] for m in (1,2,3)})==1
print('verified',sum(map(len,groups.values())))
print('group, mode, bytes, saved, models, wins, splits, training+encode ms, decode ms')
for name in sorted({s for s,i in ref})+['all']:
    g=[v for (s,i),v in groups.items() if name in ('all',s)]
    assert sum(v[0]['raw'] for v in g)==(2440000000 if name=='all' else 610000000)
    for m in range(4):
        rows=[v.get(m,v[0]) for v in g]
        n=sum(r['packed'] for r in rows)
        if not m:base=n
        print(name,m,n,base-n,sum(r['prefix'] for r in rows),
              sum(r['packed']<v[0]['packed'] for r,v in zip(rows,g)),sum(r['splits'] for r in rows),
              round(sum(r['train_us']+r['encode_us'] for r in rows)/1000,2),
              round(sum(r['decode_us'] for r in rows)/1000,2))
