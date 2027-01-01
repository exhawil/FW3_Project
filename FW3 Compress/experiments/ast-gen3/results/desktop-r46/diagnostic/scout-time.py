import csv,sys
from statistics import median as m
from collections import defaultdict
times=defaultdict(lambda:[0]*5)
seen={}
counters=defaultdict(int)
for t in csv.DictReader(open(sys.argv[1])):
    j=int(t['policy']);g=int(t['group']);r=int(t['trial'])
    assert seen.setdefault((j,g),t['fingerprint'])==t['fingerprint']
    if r<0:continue
    times[j][r]+=float(t['ms'])
    counters[j]+=int(t['removed'])
assert len(seen)==40
for i in range(8): assert seen[0,i]==seen[1,i]==seen[2,i]
for k in sorted(times):print(k,round(m(times[k]),3),round(m(100*(y/x-1) for x,y in zip(times[0],times[k])),2),counters[k]//5)
