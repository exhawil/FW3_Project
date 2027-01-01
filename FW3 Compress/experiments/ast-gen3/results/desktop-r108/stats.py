from pathlib import Path
from statistics import median as med
import csv,sys
from types import SimpleNamespace
root=Path(__file__).parent
def read(d,name):
    with (d/(name+'.csv')).open() as f:
        return [SimpleNamespace(**{k:float(v) for k,v in r.items()}) for r in csv.DictReader(f)]
def batches(name):
    d=root/name
    times=read(d,'times')
    g=read(d,'groups')
    j=read(d,'jobs')
    assert len(times)==10 and len(g)==80
    z=0
    for i,t in enumerate(times):
        gs=g[8*i:8*i+8]
        a=[]
        for k,h in enumerate(gs):
            assert h.pid==gs[0].pid and h.i==k
            w=j[z:z+int(h.count)]
            z+=len(w)
            assert len(w)==h.count and all(x.pid==h.pid and x.i==h.i for x in w)
            a.append(dict(open=h.open if k==0 else 0,read=h.loaded-h.read,plan=h.ready-h.loaded,first=h.ready-h.open if k==0 else 0,
                run=h.encoded-h.start,align=h.aligned-h.encoded,join=h.join-h.aligned,submit=h.submitted-h.join,next=h.advance-h.submitted,
                writer=h.written-h.writing,io=h.io,commit=h.commit-h.advance if k==7 else 0,
                total=h.commit if k==7 else 0,staged=h.staged/1e6,moved=h.moved/1e6,work=sum(x.done-x.go for x in w),
                wait=sum(x.go-x.gate for x in w),ticks=sum(x.ticks for x in w)/1e6,
                idle=h.writing-gs[k-1].written if k else 0,blocking=max(0,h.aligned-max(h.encoded,gs[k-1].written)) if k else h.aligned-h.encoded,
                finish=max(x.done for x in w)-h.start,prep=h.start-h.ready))
        if t.trial>=0:yield int(t.arm)^int('reverse' in name),a
    assert z==len(j)
runs=[[],[]]
for name in sys.argv[1:]:
    for arm,a in batches(name):runs[arm].append(a)
for arm,seq in enumerate(runs):
    print('arm',arm,len(seq))
    for k in list(range(8))+[-1]:
        q=[b[k] if k>=0 else {key:sum(h[key] for h in b) for key in b[0]} for b in seq]
        print(k,' '.join('%s=%.2f'%(key,med(t[key] for t in q)) for key in q[0] if k<0 or key in ['run','align','join','next','io','idle','blocking','wait','moved']))

print('sum of intervals per run, paired change in native units')
assert len(runs[0])==len(runs[1])
def runsum(run,key):return sum(h[key] for h in run)
for key in ['read','plan','first','run','align','join','io','writer','idle','blocking','work','wait','ticks','commit','total']:
    pairs=[(runsum(a,key),runsum(b,key)) for a,b in zip(*runs)]
    diff=[b-a for a,b in pairs]
    print('%s %+.3f %d/%d'%(key,med(diff),sum(x<0 for x in diff),len(diff)))
