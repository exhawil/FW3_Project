import csv,sys
from pathlib import Path
from statistics import median as med
from types import SimpleNamespace
from collections import defaultdict
def load(name):
    return [SimpleNamespace(**{k:float(v) for k,v in r.items()}) for r in csv.DictReader((Path(sys.argv[1])/(name+'.csv')).open())]
groups,jobs=load('groups'),load('jobs')
labels='open first read plan run align join submit next writer io commit total staged moved work waiting ticks'.split()
def stats(g,j):
    return [g.open if not g.i else 0,g.ready-g.open if not g.i else 0,g.loaded-g.read,g.ready-g.loaded,g.encoded-g.start,g.aligned-g.encoded,g.join-g.aligned,g.submitted-g.join,g.advance-g.submitted,g.written-g.writing,g.io,g.commit-g.advance if g.i==7 else 0,g.commit if g.i==7 else 0,g.staged/1e6,g.moved/1e6,sum(w.done-w.go for w in j),sum(w.go-w.gate for w in j),sum(w.ticks for w in j)/1e6]
by=defaultdict(list)
for g in groups:
    j=[x for x in jobs if x.pid==g.pid and x.i==g.i]
    assert len(j)==g.count
    if not g.i:by[g.arm].append([])
    by[g.arm][-1].append(stats(g,j))
for arm,v in by.items():
    assert all(len(r)==8 for r in v)
    v=v[1:]
    print('arm',int(arm),len(v))
    vals=list(zip(*[list(map(sum,zip(*r))) for r in v]))
    print(' '.join('%s=%.2f'%(k,med(t)) for k,t in zip(labels,vals)))
    print(' '.join('%.2f'%t for t in vals[12]))
    print('  read pool align join next writer writeIO staged busy wait ticks')
    for i in range(8):
        measures=[med(l) for l in zip(*(r[i] for r in v))]
        print(i,*['%.2f'%measures[k] for k in [2,4,5,6,8,9,10,13,15,16,17]])
