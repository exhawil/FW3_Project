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
    report('medium-'+str(n),[here/d/('02-medium-%d.csv'%n) for d in ['final','final-reverse']])
if (here/'exe').is_dir():
    manifest=read(here/'exe'/'sources.csv')
    print('EXEs',len(manifest),sum(int(r['bytes']) for r in manifest))
    for n in [1,20]:
        report('exe-'+str(n),[here/'exe'/('06-exe-%d-%d.csv'%(n,i)) for i in [0,1]])
if (here/'dll').is_dir():
    report('dll-20',[here/'dll'/('05-dll-20-%d.csv'%i) for i in [0,1]])
