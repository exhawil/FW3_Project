import csv,sys
from pathlib import Path
from statistics import median
def table(folder,name,reverse):
    with (Path(folder)/name).open() as fp: rows=list(csv.DictReader(fp))
    assert len(rows)==10
    for i in (0,1):
        arm=[r for r in rows if int(r['arm'])==i]
        assert [int(r['trial']) for r in arm]==[-1,0,1,2,3]
        assert len(set(r['bytes'] for r in arm))==1
    pairs=[]
    for t in range(4):
        pair=sorted((r for r in rows if int(r['trial'])==t),key=lambda r:r['arm'],reverse=reverse)
        pairs.append(pair)
    return pairs
dirs=list(map(Path,sys.argv[1:]))
for p in sorted(dirs[0].glob('0*.csv')):
    pairs=[]
    for i,folder in enumerate(dirs):pairs+=table(folder,p.name,i%2!=0)
    assert len({(x['bytes'],y['bytes']) for x,y in pairs})==1
    a,b=map(lambda x:int(x['bytes']),pairs[0])
    print(p.stem,len(pairs),a,b,b-a,'%+.4f%%'%(100*(b/a-1)))
    for key in ['pack_ms','unpack_ms','pack_peak','unpack_peak']:
        scale=1048576 if key.endswith('peak') else 1
        x,y=zip(*[[float(r[key])/scale for r in pair] for pair in pairs])
        print(key,'%.3f %.3f %+.3f%%'%(median(x),median(y),100*median(b/a-1 for a,b in zip(x,y))),sum(b<a for a,b in zip(x,y)))
