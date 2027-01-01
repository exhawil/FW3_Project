import csv,sys,statistics,itertools
from pathlib import Path
from types import SimpleNamespace as N
d=Path(sys.argv[1])
def rows(name):
    return [N(**{k:float(v) for k,v in r.items()}) for r in csv.DictReader((d/name).open())]
jobs=rows('jobs.csv')
groups=rows('groups.csv')
trials=[list(g) for _,g in itertools.groupby(jobs,key=lambda j:j.pid)]
assert len(trials)==5 and len(groups)==40
names=['probe','route','digest','gaps','codec','seal']
if hasattr(jobs[0],'match'):
    names+=['match','command','scan','emit','lit','litinner','index','innerhash','choose','adjust','other']
def measures(j):
    if hasattr(j,'match'):j.other=j.codec-j.lit-j.match-j.command-j.index-j.innerhash-j.choose-j.adjust
    return [j.n,j.inner,j.bytes,j.gate-j.start-j.probe,j.go-j.gate,j.done-j.go,*[getattr(j,k) for k in names]]
for part in ['all','plain','linked','last']:
    table=[]
    for t,trial in enumerate(trials[1:],1):
        a=[j for j in trial if part=='all' or part=='linked' and j.type>=7 or part=='plain' and j.type<7]
        if part=='last':a=[max([j for j in trial if j.i==i],key=lambda j:j.done) for i in range(8)]
        assert sum(j.n for j in trial)==610000000
        table.append([len(a)]+[sum(v) for v in zip(*map(measures,a))])
    print(part,' '.join('%s=%.3f'%(name,statistics.median(v)) for name,v in zip(['jobs','input','inner','wire','scoutwait','writerwait','work']+names,zip(*table))))
