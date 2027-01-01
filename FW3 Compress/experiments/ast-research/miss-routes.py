"""Attribute changes to the path that actually handled each frame."""
import csv,sys
from pathlib import Path
from statistics import median
from collections import defaultdict,Counter

root=Path(sys.argv[1])
def rows(i):
    with (root/(str(i)+'.csv')).open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))
def key(r):return int(r['set']),int(r['frame'])
policy={}
for r in rows(1833):
    if int(r['probes']):
        p=int(r['policy'])
        assert policy.setdefault(key(r),p)==p
assert Counter((s,p) for (s,i),p in policy.items())=={(1,0):36,(1,2):110,(2,0):52,(2,1):94}
for run in map(int,sys.argv[2:]):
    group=defaultdict(list)
    keys=('enc','ec','dec','dc')
    for r in rows(run):
        if int(r['pass'])>=0:
            group[key(r),int(r['mode'])].append(tuple(int(r[k]) for k in keys))
    assert len(group)==3*len(policy) and all(len(v)==6 for v in group.values())
    for s,p in ((1,2),(1,0),(2,0),(2,1)):
        frames=[k for k in policy if k[0]==s and policy[k]==p]
        values=[[list(map(median,zip(*group[k,m]))) for m in range(3)] for k in frames]
        for j,field in enumerate(keys):
            base=sum(r[0][j] for r in values)
            report=[]
            for m in (1,2):
                changes=[100*(r[m][j]/r[0][j]-1) for r in values]
                report.extend((sum(v<0 for v in changes),round(median(changes),3),
                               round(100*(sum(r[m][j] for r in values)/base-1),3)))
            print(run,s,p,len(frames),field,round(base/1e6,3),*report)
