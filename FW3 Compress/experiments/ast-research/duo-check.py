import csv,sys
from pathlib import Path
root=Path(sys.argv[1]).parent
id=int(Path(sys.argv[1]).stem)
def rows(n):
    with (root/f'{n}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:(float(v) if k.endswith('_us') else int(v)) for k,v in r.items() if k!='set'}
ref={r['frame']:r for r in rows(1304) if r['mode']==0}
assert len(ref)==146 and id in (1445,1446)
v=list(rows(id))
selected=range(11) if id==1445 else (0,4,9,10)
assert [(r['frame'],r['mode']) for r in v]==[(i,(i+j)%11) for i in range(146) for j in range(11) if (i+j)%11 in selected]
if id==1446:
    original={(r['frame'],r['mode']):r for r in rows(1445)}
    for r in v:
        assert all(original[r['frame'],r['mode']][k]==v for k,v in r.items() if not k.endswith('_us'))
for r in v:
    a=ref[r['frame']]
    assert all(r[k]==a[k] for k in ['tag','raw','packed'])
    assert min(r.values())>=0 and min(r[k] for k in ('prep_us','enc_us','dec_us','literals','bytes'))>0
    assert r['literals']<=r['raw'] and 2*r['pairs']+r['escapes']<=r['literals']
    m=r['mode']
    if not m:assert r['bytes']==a['bytes']+1 and not r['pairs'] and not r['escapes'] and r['model']==1
    else:assert r['model']==2+3*(8<<((m-1)%5))
    assert r['header']%12==0
print('mode frames wire saved wins pairs escapes model header prep-ms encode-ms decode-ms')
for m in selected:
    sub=[r for r in v if r['mode']==m]
    def total(k):return sum(r[k] for r in sub)
    assert total('raw')==610000000 and total('packed')==236699122
    print(m,len(sub),total('bytes'),total('packed')-total('bytes'),sum(r['bytes']<r['packed'] for r in sub),
          *(total(k) for k in ('pairs','escapes','model','header')),*(round(total(k)/1000,1) for k in ('prep_us','enc_us','dec_us')))
