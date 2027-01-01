from pathlib import Path
import csv
root=Path(__file__).parent/'cost'
def table(f):
    with f.open() as fp:return list(csv.reader(fp))
for panel in ('01-easy','02-medium'):
    print(panel,'base extra delta')
    allrows=[]
    for name in ['base','extra']:
        f=panel+'-'+name+'.csv'
        a,b=table(root/f)[1:]
        assert a[3]==b[3] and a[-2:]==b[-2:]
        rows=table(root/('counts-'+f))
        assert len(rows)==25 and rows[0][0]=='policy'
        x=[list(map(int,r[3:])) for r in rows[1:]]
        assert not any(map(sum,x[4:]))
        totals=[sum(r[j] for r in x[:3]) for j in range(4)]
        allrows.append(totals+x[3]+[int(a[3])])
    for key,a,b in zip('blocks commands parsed literals writes writtenCmd commandBytes length3 length4 rank1gap12 fallback tooBig packetBytes'.split(),*allrows):
        print(key,a,b,b-a)
