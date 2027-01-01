import csv,sys
from pathlib import Path
from statistics import median
root=Path(sys.argv[1])
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:yield from csv.DictReader(f)
base=[r for r in read(1964) if r['trial']=='0' and r['mode']=='5']
it=iter(read(1966))
part=0
for s in (1,2):
    runs=[[0]*7 for m in range(7)]
    counts=[0]*7
    for f in base:
        if int(f['set'])!=s:continue
        sums=[0]*4
        for j in range(int(f['calls'])):
            for t in range(-1,7):
                for k in range(7):
                    r={a:int(b) for a,b in next(it).items()}
                    m=k if t<0 else (k+t+part)%7
                    assert (r['set'],r['frame'],r['part'],r['trial'],r['mode'])==(s,int(f['frame']),part,t,m)
                    key=[r[a] for a in ('bytes','tokens','prefix','residue','kept')]
                    if t==-1 and k==0:
                        expected=key
                        for a,x in enumerate((r['bytes'],r['tokens'],int(r['prefix']>0),r['bytes']-r['residue'])):sums[a]+=x
                    assert key==expected and r['ticks']>0
                    if t>=0:runs[m][t]+=r['ticks']
            part+=1
        assert sums==[int(f[a]) for a in ('bytes','tokens','mixed','skipped')]
    for m,v in enumerate(runs):
        print(s,m,round(median(v)/1e6,4),round(median([100*(x/y-1) for x,y in zip(v,runs[0])]),3),sum(x<y for x,y in zip(v,runs[0])))
assert next(it,None) is None
print(part,'sections')
