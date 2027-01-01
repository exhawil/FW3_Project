from pathlib import Path
import csv,sys
root=Path(sys.argv[1])
def rows(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(x) for k,x in r.items()} for r in csv.DictReader(f)]
def frames(i):
    a=rows(i)
    assert len(a)==584 and [(r['set'],r['frame']) for r in a]==[(s,j) for s in range(1,5) for j in range(146)]
    return a
wire=frames(1863)
vol=frames(1864)
for a,b,c in zip(wire,vol,frames(1860)):
    assert all(a[k]==b[k]==c[k] for k in ('set','frame','raw','packed'))
    assert a['packed']==sum(a[k] for k in 'outer zhead plain rle sparse records stock seq dict storedWire coded'.split())
    assert b['raw']==sum(b[k] for k in 'direct copy literal sparse other'.split())
    assert (a['opened'],a['sparseCopy'])==(b['literal'],b['sparse'])
for old,new in ((frames(1776),wire),(frames(1777),vol)):
    assert all(a==b for a,b in zip(old,new) if a['set']!=2)
    print({k:d for k in old[0] if (d:=sum(b[k]-a[k] for a,b in zip(old,new)))})
def bill(i,w,v):
    it=iter(rows(i));parts=[]
    for a,b in zip(w,v):
        total=count=j=0
        while True:
            r=next(it)
            assert (r['set'],r['frame'])==(a['set'],a['frame'])
            if r['part']==-1:
                assert r['bytes']==a['packed'] and r['gapHead']==a['raw'] and count==r['n']==b['commands']
                assert total==(a['seq'] if a['type'] in (238,239) else 0)
                break
            assert r['part']==j and r['bytes']*8==sum(list(r.values())[5:])
            j+=1;total+=r['bytes'];count+=r['n'];parts.append(r)
    assert next(it,None) is None
    with (root/f'{i}.counts').open(encoding='utf-8-sig') as f:
        counts=[list(map(int,r)) for r in csv.reader(f)]
    assert [r[:3] for r in counts]==[[s,g,l] for s in (1,2) for g in range(6) for l in range(3,9)]
    for s in (1,2):
        assert sum(sum(r[3:]) for r in counts if r[0]==s)==sum(r['n'] for r in parts if r['set']==s)
    return parts
a=bill(1865,frames(1776),frames(1777))
b=bill(1866,wire,vol)
assert [r for r in a if r['set']==1]==[r for r in b if r['set']==1]
for k in list(a[0])[3:]:
    x,y=[sum(r[k] for r in z if r['set']==2) for z in (a,b)]
    print(k,x,y,(y-x)/(1 if k in ('n','bytes') else 8))
data=iter(rows(1867))
sums=[[[0]*2 for m in range(16)] for s in range(2)]
for r in b:
    for m in range(16):
        x=next(data)
        assert all(x[k]==r[k] for k in ('set','frame','part','n'))
        assert x['mode']==m and x['control']==r['bytes'] and x['bytes']>=2
        d=x['bytes']-x['control']
        if not m:assert d==0
        sums[r['set']-1][m][r['frame']%2]+=d
assert next(data,None) is None
print('sections',len(b),'commands',sum(r['n'] for r in b))
for m,(x,y) in enumerate(zip(*sums)):
    print(m,*x,*y,sum(x),sum(y),sum(x+y))
