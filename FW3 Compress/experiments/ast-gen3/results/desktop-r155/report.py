import csv,collections
from pathlib import Path
rows={}
def load(file):
    for r in csv.DictReader(open(file)):
        arm=r['arm']
        if arm in ('4','5') and file=='extra.csv':arm='z'+arm
        key=(r['panel'],arm,r['mode'])
        assert key not in rows and len(r['sha256'])==64 and int(r['bytes'])>0
        for k in ('pack','unpack','src','encode','store','load','decode','dest','bytes'):
            r[k]=float(r[k] or 0)
        if arm in ('1','2','3','4','5','z4','z5'):
            assert min(r[k] for k in ['src','encode','store','load','decode','dest'])>0
            assert r['pack']>=r['src']+r['encode']+r['store']
            assert r['unpack']>=r['load']+r['decode']+r['dest']
        rows[key]=r
load('runs.csv')
assert len(rows)==44
if Path('extra.csv').exists():
    load('extra.csv')
    assert len(rows)==56
panels=sorted(set(k[0] for k in rows))
assert len(panels)==4
for p in panels:
    a=[rows[p,'toggle',m] for m in ('serial','parallel','full')]
    h=rows[p,'app3','full']['sha256']
    assert all(r['sha256']==h for r in a)
    print(p,'toggle',[[round(r[k],1) for r in a] for k in ('pack','unpack')])
def show(arm,mode='full'):
    group=[rows[p,arm,mode] for p in panels]
    fields=['pack','unpack','bytes','src','encode','store','load','decode','dest']
    v=[sum(r[k] for r in group) for k in fields]
    print(arm,mode,*[round(n,2) for n in v],round(100*v[2]/2440000000,3))
    return v
a,b,c=[show('toggle',m) for m in ('serial','parallel','full')]
print('reductions',[[round(100*(1-y[j]/x[j]),3) for j in (0,1)] for x,y in ((a,b),(b,c),(a,c))])
for arm in ('app1','app2','app3','R156','1','2','3','4','5','z4','z5'):
    if (panels[0],arm,'full') in rows:show(arm)
for p in panels:
    print(p,[(a,round(r['bytes']/1e6,3),round(r['pack'],1),round(r['unpack'],1)) for (s,a,m),r in rows.items() if p==s and m=='full' and a in ('app1','app2','app3','R156')])
