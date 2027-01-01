from pathlib import Path
import csv
from statistics import median as med
import struct,hashlib,sys

lab=Path(__file__).resolve().parent
def load(path):
    with path.open(newline='') as f:
        return list(csv.DictReader(f))
known={r['panel']:r['sha256'] for r in load(lab.parent/'desktop-r155/runs.csv') if r['arm']=='app3' and r['mode']=='full'}
def read(i):
    a=lab/f'D{i}.sha256'
    assert dict(x.split() for x in a.read_text().splitlines())==known
    rows=load(lab/f'D{i}.csv')
    assert len({(r['panel'],r['round'],r['arm']) for r in rows})==len(rows)
    return rows
def paired(rows,arm):
    a,b=[{(x.get('id'),x.get('panel'),x['round']):x for x in rows if int(x['arm'])==v} for v in (169,arm)]
    assert a.keys()==b.keys() and len(a)*2==len(rows) and a
    times=[[float(y[k]['ms']) for k in a] for y in [a,b]]
    changes=[100*(1-y/x) for x,y in zip(*times)]
    delta=[(int(b[k].get('peak',0))-int(a[k].get('peak',0)))/2**20 for k in a]
    print(arm,*[round(med(t),3) for t in times],round(med(changes),3),sum(d>0 for d in changes),len(a),round(med(delta),3),
          'totals',*[round(sum(t),3) for t in times],round(100*(1-sum(times[1])/sum(times[0])),3))
for i in (307,308,309):
    rows=read(i)
    assert len(rows)==16
    for arm in sorted(set(x['arm'] for x in rows)):
        series=[x for x in rows if x['arm']==arm]
        assert {x['panel'] for x in series}==known.keys()
        print(i,arm,'sums',*[round(sum(float(x[k]) for x in series),2) for k in ('wait','read','run','join','writer','late','last','total','ms')])
for arm,ids in ((180,[310]),(181,[313,315])):
    rows=[]
    for i in ids:
        if not (lab/f'D{i}.csv').exists():continue
        r=read(i)
        assert len(r)==16
        rows.extend(dict(x,id=i) for x in r)
    if rows:
        for p in sorted(known):
            print(p,end=' ')
            paired([x for x in rows if x['panel']==p],arm)
        print('all',end=' ')
        paired(rows,arm)
    path=lab/('holdout.csv' if arm==180 else 'second.csv')
    if path.exists():
        samples=load(path)
        assert len(samples)==8 and all(int(x['matched'])==7 for x in samples)
        print('independent',end=' ')
        paired(samples,arm)
def textDigest(p):
    data=p.read_bytes()
    pe=struct.unpack_from('<I',data,60)[0]
    n=struct.unpack_from('<H',data,pe+6)[0]
    start=pe+24+struct.unpack_from('<H',data,pe+20)[0]
    for off in range(start,start+n*40,40):
        if data[off:off+6]==b'.text\0':
            size,pos=struct.unpack_from('<II',data,off+16)
            return hashlib.sha256(data[pos:pos+size]).hexdigest()
    raise ValueError(p)
for file in sys.argv[1:]:
    print(Path(file).name,textDigest(Path(file)))
