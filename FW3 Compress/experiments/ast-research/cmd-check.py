from pathlib import Path
import csv,sys
from collections import Counter
p=Path(sys.argv[1])
exp=int(p.stem)
def read(id):
    with (p.parent/f'{id}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:float(v) if '.' in v else int(v) for k,v in r.items()}
def key(r):return r['set'],r['frame']
base={key(r):r for r in read(1500)}
assert len(base)==584
probe=list(read(1502))
assert list(map(key,probe))==list(base)
for r in probe:
    assert all(r[k]==base[key(r)][k] for k in ('raw','packed','seq'))
    assert r['count']>=0 and bool(r['parts'])==bool(r['seq'])
def summed(rows):
    a=Counter()
    for r in rows:a.update(r)
    return a
if exp==1502:
    for s in range(1,5):
        a=summed(r for r in probe if r['set']==s)
        print(s,a['parts'],a['count'],a['seq'],'model only',round(a['seq']-(a['ll']+a['ml']+a['rank']+a['rankbits']+a['extras'])/8))
        for i,names in [('ll','llPrev llM llD'),('ml','mlPrev mlL mlD'),('rank','dPrev offM offL offLM offShape'),('lowbits','low lowD lowM lowPrev')]:
            print(i,{k:round((a[i]-a[k])/8) for k in names.split()})
elif exp in (1503,1504,1505):
    data=list(read(exp))
    modes=8 if exp==1504 else 10
    if exp==1505:
        prev=list(read(1504))
        for j,r in enumerate(data):
            q=prev[j//10*8+(6 if j%10<5 else 5)]
            if j%5==0:assert q['bytes']==r['bytes']
            assert all(q[k]==r[k] for k in ('ideal','scaled','head','tail'))
    if exp==1504:
        prev=list(read(1503))
        for j,r in enumerate(data):
            if j%8<3:
                assert r['bytes']==prev[j//8*10+(0,3,7)[j%8]]['bytes']
            if j%8==0:
                v=probe[j//8]
                assert abs(r['ideal']-(v['ll']+v['ml']+v['rank']))<0.01 and r['tail']==v['extras']+v['rankbits']
            assert r['scaled']>=r['ideal']-0.001
    assert len(data)==584*modes
    for j,r in enumerate(data):
        q=probe[j//modes]
        assert key(q)==key(r) and r['mode']==j%modes
        assert all(r[k]==q[k] for k in ('parts','count','seq'))
        assert 0<=r['wins']<=r['parts'] and max(0,r['seq']-r['bytes'])<=r['optimistic']<=r['seq']
    for s in range(1,4):
        for m in range(modes):
            a=summed(r for r in data if r['mode']==m and r['set']==s)
            if exp in (1504,1505):
                print(s,m,a['bytes']-a['seq'],*[round(x/8) for x in (
                    a['ideal']+a['tail']-8*a['seq'],a['head'],a['scaled']-a['ideal'],
                    8*a['bytes']-a['head']-a['tail']-a['scaled'])])
            else:print(s,m,a['bytes']-a['seq'],a['wins'],a['optimistic'],round(a['encode']/1000,2),round(a['decode']/1000,2))
elif exp==1506:
    data=list(read(exp))
    assert len(data)==292*25
    for j,r in enumerate(data):
        q=probe[j//25]
        assert key(q)==key(r) and j%25==r['mode']
        assert r['seq']==q['seq'] and r['count']==q['count']
        assert 0<=r['runs']<=q['parts'] and r['bytes']>=2*q['parts']+11*r['runs']
    for s in (1,2):
        for mode in range(25):
            v=[r for r in data if r['mode']==mode and r['set']==s]
            delta=[r['bytes']-r['seq'] for r in v]
            print(s,mode,v[0]['span'],v[0]['budget'],sum(delta),sum(x<0 for x in delta),sum(min(x,0) for x in delta))
elif exp in (1507,1508,1509,1511):
    data=list(read(exp))
    if exp!=1509:
        prior=[x for x in read(1505) if x['mode']==4]
        assert list(map(key,data))==list(base)
        for r,q,c in zip(data,prior,probe):
            b=base[key(r)]
            assert r['tag']==b['type'] and r['raw']==b['raw'] and r['base']==b['packed']
            assert r['alt']==r['base']+q['bytes']-q['seq'] and r['parts']==c['parts']
    else:
        manifest=list(csv.DictReader((p.parent/'hold1509.csv').open(encoding='utf-8-sig')))
        assert [key(r) for r in data]==[(i,j) for i,f in enumerate(manifest,1) for j in range((int(f['bytes'])+4194303)//4194304)]
        for i,f in enumerate(manifest,1):
            assert sum(r['raw'] for r in data if r['set']==i)==int(f['bytes'])
    for r in data:
        assert r['rejected']==(0 if r['tag']==139 else 3)
        assert r['best']==min(r['base'],r['alt'])
    for s in ([1,2,3,4,0] if exp!=1509 else [0]):
        v=[r for r in data if not s or r['set']==s]
        a=summed(v)
        print(s,len(v),a['raw'],a['base'],a['alt'],a['alt']-a['base'],a['best']-a['base'],
             sum(r['alt']<r['base'] for r in v),sum(r['alt']>r['base'] for r in v),
             a['rejected'],round(a['old_us']/1000,3),round(a['new_us']/1000,3))
        if exp==1511:
            print('normal vs ahead',round(a['original']/1000,3),round(a['new_us']/1000,3),
                  sum(r['original']>r['new_us'] for r in v))
        elif exp!=1507:
            print('decode ms',*[round(a[k]/1000,3) for k in ('separate','fused','copy','new_us')])
    if exp==1509:
        for ext in sorted({Path(f['file']).suffix.lower() for f in manifest}):
            v=[r for r in data if Path(manifest[r['set']-1]['file']).suffix.lower()==ext]
            a=summed(v)
            print(ext,len(v),a['raw'],a['alt']-a['base'],a['best']-a['base'])
        old=set()
        for path in p.parent.glob('hold*.csv'):
            if path.stem!='hold1509':
                old.update(r.get('sha256') for r in csv.DictReader(path.open(encoding='utf-8-sig')))
        new={f['sha256'] for f in manifest}
        assert len(new)==len(manifest) and not new.intersection(old)
elif exp in (1510,1512):
    [r]=read(exp)
    assert r['transitions']==511*256 and r['restores']==512*4
    assert r['mutations']%8==0 and r['invalid']==512*4+r['mutations']
    if exp==1512:assert [r]==list(read(1510))
    print(r)
elif exp==1513:
    from statistics import median
    ref={key(r):r for r in read(1511) if r['tag']!=139}
    data=list(read(exp))
    assert [(key(r),r['trial'],r['mode']) for r in data]==[(k,t,(k[1]+t+j+1)%2) for k in ref for t in range(-1,4) for j in range(2)]
    fields=('elapsed','literals','commands','copy','transform','digest')
    for r in data:
        assert r['alt']==ref[key(r)]['alt']
        assert sum(r[k] for k in fields[1:])<=r['elapsed']+0.01
        if not r['mode']:assert not r['copy']
    for s in (1,2,3):
        for m in (0,1):
            times=[summed(r for r in data if r['trial']==t and r['set']==s and r['mode']==m) for t in range(4)]
            print(s,m,*[round(median(a[k] for a in times)/1000,3) for k in fields])
elif exp==1514:
    from statistics import median
    ref={key(r):r for r in read(1511) if r['tag']!=139}
    data=list(read(exp))
    assert [(key(r),r['trial'],r['mode']) for r in data]==[(k,t,(k[1]+3*(t+1)+j)%8) for k in ref for t in range(-1,4) for j in range(8)]
    elapsed={}
    for r in data:
        assert r['alt']==ref[key(r)]['alt'] and r['elapsed']>0
        if r['trial']>=0:elapsed.setdefault((key(r),r['mode']),[]).append(r['elapsed'])
    for s in (1,2,3):
        by={}
        for m in range(8):
            by[m]=[median(elapsed[k,m]) for k in ref if k[0]==s]
            print(s,m,round(sum(by[m])/1000,3),end=' ')
            if m>1:print(sum(x<y for x,y in zip(by[m],by[1])),round(100*(sum(by[m])/sum(by[1])-1),2))
            else:print()
else:raise ValueError(exp)
