import csv,sys
from pathlib import Path

path=Path(sys.argv[1])
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))

data=[{k:int(v) for k,v in r.items()} for r in rows(path.stem)]
it=iter(data)
index=frames=raw=packed=commands=0
hashes=set()
for manifest,reference in zip((1524,1700,1607,1717,1740,1809),(1771,1772,1773,1774,1775,1809)):
    old={(int(r['file']),int(r['frame'])):r for r in rows(reference) if r['trial']=='0' and r['mode']==('0' if reference==1809 else '1')}
    for f,meta in enumerate(rows('hold'+str(manifest))):
        hashes.add(meta['sha256'])
        left=int(meta['bytes'])
        for j in range((left+4194303)//4194304):
            control=old.pop((f,j))
            size=min(left,4194304)
            left-=size
            count=section=0
            while True:
                a=next(it)
                assert (a['set'],a['frame'],a['section'])==(index,j,section)
                if a['periods']==99:
                    assert a['count']==count and a['control']==size==int(control['raw'])
                    assert a['packed']==int(control['packed'])
                    if section:assert a['copied'] in (238,239)
                    raw+=size
                    packed+=a['packed']
                    frames+=1
                    commands+=count
                    break
                for k,r in enumerate((a,next(it),next(it))):
                    assert all(a[key]==r[key] for key in ('set','frame','section','control','count'))
                    assert r['periods']==[0,1,4][(section+k)%3]
                    assert r['packed']>=2 and 0<=r['copied']<=r['count']
                section+=1
                count+=a['count']
        index+=1
    assert not old
assert next(it,None) is None
print(index,len(hashes),frames,raw,packed,commands)
for m in (0,1,4):
    for threshold in (32,43690):
        sub=[r for r in data if r['periods']==m and 0<r['count']<=threshold]
        d=[r['control']-r['packed'] for r in sub]
        print(m,threshold,len(d),sum(x>0 for x in d),sum(x<0 for x in d),sum(d),sum(x for x in d if x>0))
