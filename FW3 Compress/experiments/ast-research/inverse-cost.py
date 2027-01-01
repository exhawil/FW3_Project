import csv,sys
from pathlib import Path
from statistics import median
p=Path(sys.argv[1])
with (p.parent/'1201.csv').open() as f:
    ref={int(r['frame']):r for r in csv.DictReader(f) if r['set']=='02-medium' and r['mode']=='4'}
groups={}
with p.open() as f:
    for x in csv.DictReader(f):
        r={k:float(v) if k=='elapsed_us' else int(v) for k,v in x.items()}
        i=r['frame']
        for k in ['raw','packed','prefix','splits']:assert r[k]==int(ref[i][k])
        assert r['layers']=={0:0,3:1,4:2}[int(ref[i]['used'])]
        groups.setdefault(i,[]).append(r)
assert len(groups)==146
for i,rs in groups.items():
    assert [(r['trial'],r['mode']) for r in rs]==[(t,(j+i+3*(t+1))%11) for t in range(-1,7) for j in range(11)
            if rs[0]['layers']==2 or (j+i+3*(t+1))%11==10]
    assert len({(r['blocks'],r['literals']) for r in rs})==1
full=[rs for rs in groups.values() if rs[0]['layers']==2]
print(len(full),'frames',*(sum(rs[0][k] for rs in full) for k in ('blocks','literals','splits')),'blocks bytes splits')
for m in range(11):
    print(m,round(sum(median(r['elapsed_us'] for r in rs if r['mode']==m and r['trial']>=0) for rs in full)/1000,3))
