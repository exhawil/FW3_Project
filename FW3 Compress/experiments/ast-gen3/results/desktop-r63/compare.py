import csv,sys
from statistics import median as m
from pathlib import Path
from collections import defaultdict,Counter
for p in sorted(Path(__file__).resolve().parent.glob('*.csv')):
 d=defaultdict(lambda:defaultdict(list))
 for t in csv.DictReader(p.open()):
    assert int(t['trial']) in range(-1,4)
    d[(int(t['pos']),int(t['n']))][int(t['mode'])].append(t)
 print(p.stem,len(d))
 R=[]
 for k,v in d.items():
    r={q:int(y) for q,y in v[0][0].items() if q not in ('pack_us','unpack_us','wire')}
    for j,rows in v.items():
        assert len(rows)==5 and len({(row['wire'],row['bytes']) for row in rows})==1
        rows=rows[1:]
        r[j]=int(rows[0]['bytes'])
        r['p',j]=m(float(a['pack_us']) for a in rows)
        r['u',j]=m(float(a['unpack_us']) for a in rows)
    R.append(r)
 a=[r for r in R if r['layouts']&1]


 assert sum(r['n'] for r in a)==610000000
 for mask in [1,2]:
    b=[r for r in R if r['layouts']&mask]
    assert sum(r['n'] for r in b)==610000000
    print('no links',mask,len(b),*[sum(r[j]+4 for r in b)+120 for j in (0,42,74,77)])
 for prof in sorted(set(r['profile'] for r in a)):
    b=[r for r in a if r['profile']==prof]
    print(prof,len(b),'auto',sum(r[0] for r in b))
    for j in (0,42,74,77):
        print(j,sum(r[j]-r[0] for r in b),sum(r[j]<r[0] for r in b),*[round(sum(r[k,j] for r in b)/1000,1) for k in 'pu'])
 signals={int(q['pos']):{k:int(v) for k,v in q.items()} for q in csv.DictReader((p.parent.parent/"desktop-r64"/"signals"/p.name).open())}
 for r in a:
    s=signals[r['pos']]
    assert s['profile']==r['profile'] and s['n']==r['n']
    r.update(s)
 for label,f in [('chains',lambda r:r['chains']>=32),('controls',lambda r:r['ascii']>=2048 and r['low']-r['zeros']<=32),('both',lambda r:r['ascii']>=2048 and r['low']-r['zeros']<=32 and r['pairs']>=32)]:
    c=[r for r in a if r['profile']==74 and r['n']>=131072 and f(r)]
    print(label,len(c),sum(r[77]-r[0] for r in c),sum(max(0,r[77]-r[0]) for r in c))
