import csv
from pathlib import Path
from statistics import median
here=Path(__file__).resolve().parent
def read(path):
    with path.open() as f:return list(csv.DictReader(f))
def report(key,paths):
    pairs=[]
    for rev,path in enumerate(paths):
        rows=read(path)
        assert len(rows) in (10,14,18)
        for i in range(-1,len(rows)//2-1):
            pair=sorted([r for r in rows if int(r['trial'])==i],key=lambda r:int(r['arm']),reverse=bool(rev))
            assert sorted(r['arm'] for r in pair)==['0','1']
            pairs.append(pair)
    assert len({r['source'] for pair in pairs for r in pair})==1
    assert len({(r['wire'],r['bytes']) for p in pairs for r in p})==1
    for a in range(2):
        assert len({(p[a]['wire'],p[a]['bytes']) for p in pairs})==1
    pairs=[p for p in pairs if int(p[0]['trial'])>=0]
    print(key,len(pairs),*[p['bytes'] for p in pairs[0]])
    for field in ('pack_ms','unpack_ms','cycles'):
        before,after=zip(*[[float(r[field]) for r in p] for p in pairs])
        if not before[0]:continue
        print(field,'%.3f %.3f %+.3f%%'%(median(before),median(after),100*median(b/a-1 for a,b in zip(before,after))),sum(b<a for a,b in zip(before,after)))
for n in [1,20]:
    report('easy-'+str(n),[here/d/('01-easy-%d.csv'%n) for d in ['final','final-reverse']])
    report('medium-'+str(n),[here/d/('02-medium-%d.csv'%n) for d in ['final','final-reverse']])

for kind in ('01-easy','02-medium','03-hard','04-random'):
    for n in [1,20]:
        report('R100 '+kind+'-'+str(n),[here/d/(kind+'-%d.csv'%n) for d in ['clean','clean-reverse']])
