import csv,sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
def read(p):
    with p.open() as f:
        for r in csv.DictReader(f):
            yield {k:v if k=="set" else float(v) if "." in v else int(v) for k,v in r.items()}
packed=(path/'walk-packed.csv').is_file()
audit=list(read((path.parent/'1209' if packed else path)/'walk-audit.csv'))
ref={(r['set'],r['frame']):r for r in read(path.parent/'1191.csv')}
assert len(audit)==1168 and len(ref)==584
assert [(r['set'],r['frame'],r['width']) for r in audit]==[(s,i,w) for s,i in ref for w in (6,7)]
for r in audit:
    old=ref[r['set'],r['frame']]
    assert all(r[k]==old[k] for k in ('raw','route','packed'))
    assert r['probes']==sum(r[k] for k in ('misses','repeats','left','right'))
    assert r['tagChecks']==2*(r['misses']+r['right'])+r['left']
    assert r['left']+r['right']<=r['sourceChecks']<=r['tagChecks']
    assert not r['stale'] and not r['notOlder']
for w in (6,7):
    rows=[r for r in audit if r['set']=='02-medium' and r['width']==w and r['probes']]
    a={k:sum(r[k] for r in rows) for k in rows[0] if k!='set'}
    hits=a['left']+a['right']
    print(w,len(rows),{k:a[k] for k in list(a)[5:]})
    print('miss %, verification %, repeat short %, direct short %, near %',
          *(round(100*x/y,3) for x,y in ((a['misses'],a['probes']),(a['sourceChecks'],a['tagChecks']),
              (a['repeatShort'],a['repeats']),(a['directShort'],hits),(a['oldNear'],hits))))
edge=list(read(path/'walk-edge.csv'))
patterns=4 if packed or any(r['pattern']==3 for r in edge) else 3
assert len(edge)==54*patterns
assert {(r['length'],r['pattern']) for r in edge}=={(n+i,p) for n in (4096,65536,131072,262144,4194304)
    for i in (-13,-12,-11,-8,-1,0,1,7,8,11,12,13) if n+i<=4194304 for p in range(patterns)}
print('edge',len(edge),sum(bool(r['probes']) for r in edge),'active')
if packed:
    assert edge==list(read(path/'walk-guard.csv'))
    assert [r for r in edge if r['pattern']<3]==[r for r in read(path.parent/'1209'/'walk-edge.csv') if r['pattern']<3]
    print('7-byte guarded',sum(r['route']==243 and bool(r['probes']) for r in edge))
    assert any(r['route']==243 and r['probes'] for r in edge)
screen={}
modes=[0,573]+list(range(617,629) if packed else range(605,617))
ref={(r['set'],r['block']):r['bytes'] for r in read(path.parent/'1181.csv') if r['mode']==573 and not r['trial']}
for r in read(path/('walk-packed.csv' if packed else 'walk-screen.csv')):
    k=r['set'],r['frame']
    assert r['packed']==ref[k]
    screen.setdefault(k,[]).append(r)
assert set(screen)=={(s,i) for s in ('01-easy','02-medium','03-hard') for i in (range(16) if s!='03-hard' else (4,5,7))}
for (s,i),rs in screen.items():
    assert [(r['trial'],r['mode']) for r in rs]==[(t,modes[(i+5*(t+1)+j)%len(modes)]) for t in range(-1,7) for j in range(len(modes))]
print('screen',sum(map(len,screen.values())))
for name,route in [('01-easy',0),('02-medium',0),('02-medium',74),('02-medium',243)]:
    rows=[rs for (s,i),rs in screen.items() if s==name and (not route or rs[0]['route']==route)]
    print(name,route,len(rows),'mode ms wins vs 573')
    def times(m):
        return [median(r['encode_us'] for r in rs if r['trial']>=0 and r['mode']==m) for rs in rows]
    for m in modes:
        a,b=times(m),times(573)
        print(m,round(sum(a)/1000,3),sum(x<y for x,y in zip(a,b)))
