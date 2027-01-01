import csv,sys
from pathlib import Path
path=Path(sys.argv[1])
lift='--lift' in sys.argv
cases=4 if lift else 5
def read(file):
    with file.open() as f:
        for r in csv.DictReader(f):
            yield {k:v if k=='set' else float(v) if '.' in v else int(v) for k,v in r.items()}
ref={(r['set'],r['frame']):r for r in read(path.parent/'1199.csv') if not r['mode']}
assert len(ref)==584
groups={}
for r in read(path):
    k=r["set"],r["frame"]
    orig=ref[k]
    assert r['raw']==orig['raw'] and 0<=r['seen']<=orig['literals']
    m=r["mode"]
    row=groups.setdefault(k,{})
    assert m not in row
    row[m]=r
    u=r['used']
    if lift:
        assert u in (0,m) or (m in (2,4) and u==m-1)
        if r['seen']<16384:assert not u
        if u:
            tables=(1+(u-1)%2)*(4 if u<=2 else 8)
            assert 3*tables+1<=r['prefix']<=515*tables+1 and r['prefix']%2==1
        else:assert r['prefix']==int(m!=0)
    else:
        assert u in (0,m)
        if r['seen']<4096:assert u==0
        assert r['prefix']==([1,33,33,513,2049,4353][u] if m else 0)
    if not r['used']:assert r['packed']==orig['packed']+int(m!=0)
assert groups.keys()==ref.keys()
for k,row in groups.items():
    assert list(row)==[0]+[1+(k[1]+j)%cases for j in range(cases)]
    assert len({row[m]['seen'] for m in range(1,cases+1)})==1
print('verified',sum(map(len,groups.values())))
print('group mode bytes saved prefix active wins encode_ms decode_ms')
for name in sorted({s for s,i in ref})+['all']:
    g=[v for (s,i),v in groups.items() if name in ('all',s)]
    assert sum(v[0]['raw'] for v in g)==(2440000000 if name=='all' else 610000000)
    for m in range(cases+1):
        rows=[v[m] for v in g]
        n=sum(r['packed'] for r in rows)
        if not m:base=n
        print(name,m,n,base-n,sum(r['prefix'] for r in rows),sum(bool(r['used']) for r in rows),
              sum(r['packed']<v[0]['packed'] for r,v in zip(rows,g)),
              *(round(sum(r[key] for r in rows)/1000,2) for key in ('encode_us','decode_us')))
