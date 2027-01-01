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
        assert len(rows) in (10,14,18,22)
        for i in range(-1,len(rows)//2-1):
            pair=sorted([r for r in rows if int(r['trial'])==i],key=lambda r:int(r['arm']),reverse=bool(rev&1))
            assert sorted(r['arm'] for r in pair)==['0','1']
            pairs.append(pair)
    assert len({r.get('source') for pair in pairs for r in pair})==1
    for a in range(2):
        assert len({(p[a].get('wire'),p[a]['bytes']) for p in pairs})==1
    pairs=[p for p in pairs if int(p[0]['trial'])>=0]
    print(key,len(pairs),*[p['bytes'] for p in pairs[0]])
    for field in ('pack_ms','unpack_ms','cycles'):
        if field not in pairs[0][0]:continue
        before,after=zip(*[[float(r[field]) for r in p] for p in pairs])
        if not before[0]:continue
        print(field,'%.3f %.3f %+.3f%%'%(median(before),median(after),100*median(b/a-1 for a,b in zip(before,after))),sum(b<a for a,b in zip(before,after)))
import sys
folder=sys.argv[1]
for name in ['01-easy','02-medium']:
    if folder=='stripe-reverse':
        f=name+'-20.csv'
        report(f,[here/'stripe'/f,here/folder/f])
        continue
    old=[here/k/(name+'-20.csv') for k in ('vector','shared-reverse')]
    new=[here/folder/(name+'-20-%d.csv'%i) for i in (0,1)]
    report(name+' confirmation',new)
    if folder=='confirm':report(name+' all',old+new)
