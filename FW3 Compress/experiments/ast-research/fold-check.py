from pathlib import Path
from statistics import median
import sys,csv
path=Path(sys.argv[1])
exp=int(path.stem)
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
ctrl=rows(1635)
assert len(ctrl)==584
data=rows(exp)
if exp==1665:
    rounds=[(0,1,2),(1,2,0),(2,0,1),(2,1,0),(1,0,2),(0,2,1)]
    index=0
    for a in ctrl:
        for t in range(-1,6 if a['set']<3 else 0):
            for j,k in enumerate(rounds[(a['frame']+t+1)%6]):
                b=data[index];index+=1
                assert (a['set'],a['frame'],a['trial'],t,j,k)==tuple(b[q] for q in ('set','frame','packed','pass','pos','reader'))
                assert b['ns']>0 and b['cycles']>0
    assert index==len(data)
    for s in (1,2):
        for metric in ('ns','cycles'):
            a={(b['frame'],b['pass'],b['reader']):b[metric] for b in data if b['set']==s and b['pass']>=0}
            def total(k,t):return sum(a[i,t,k] for i in range(146))
            r=[[total(k,t) for t in range(6)] for k in range(3)]
            print(s,metric,'total medians',*[round(median(v)/1e6,3) for v in r])
            for k in (1,2):
                print(k,'paired %',[round(100*(u/v-1),2) for u,v in zip(r[k],r[0])])
elif exp==1666:
    assert len(data)==len(ctrl)*32
    for j,a in enumerate(rows(1622)[::17]):
        v=data[j*32:(j+1)*32]
        assert [b['mode'] for b in v]==list(range(32))
        assert all((r['set'],r['frame'],r['count'],r['parts'])==(a['set'],a['frame'],a['count'],a['parts']) for r in v)
    for s in (1,2):
        def cost(j):
            return sum(r['header']+r['tail']+r['model'] for r in data[j::32] if r['set']==s)
        print(s,[round((cost(j)-cost(0))/8) for j in range(32)])
elif exp in (1667,1668):
    count={1667:5,1668:8}[exp]
    assert len(data)==len(ctrl)*count
    for j,a in enumerate(rows(1622)[::17]):
        v=data[j*count:(j+1)*count]
        assert [b['mode'] for b in v]==list(range(count))
        assert v[0]['bytes']==a['bytes']
        assert all((r['set'],r['frame'],r['count'],r['parts'])==(a['set'],a['frame'],a['count'],a['parts']) for r in v)
        assert all(not r['parts'] or min(r['enc'],r['dec'],r['bytes'])>0 for r in v)
    for s in (1,2):
        for j in range(count):
            size,enc,dec=[sum(r[k] for r in data[j::count] if r['set']==s) for k in ('bytes','enc','dec')]
            if not j:base=size
            print(s,j,size,size-base,round(enc/1e6,2),round(dec/1e6,2))
elif exp in (1669,1670):
    v=rows(1667)
    if exp==1670:assert data==rows(1669)
    for j,(a,b) in enumerate(zip(ctrl,data,strict=True)):
        expect=a.copy()
        if a['newtag'] in (224,225):
            expect['newtag']+=8
            delta=v[5*j+2]['bytes']-v[5*j]['bytes']
            expect['expected']+=delta
            expect['trial']+=delta
        assert expect==b and b['identical'],(a,b,expect)
    for s in (1,2,3,4):
        print(s,sum(a['trial'] for a in data if a['set']==s))
elif exp in (1677,1726):
    assert rows(1614)==ctrl
    tags=(232,233) if exp==1677 else (236,237)
    for a,b,c in zip(rows(1621),data,rows(1670 if exp==1677 else 1709),strict=True):
        assert b['packed']==c['trial'] and b['type']==c['newtag']
        delta=b['packed']-a['packed']
        updated=dict(a,packed=b['packed'],type=b['type'],seq=a['seq']+delta)
        assert updated==b and (not delta or b['type'] in tags)
    for s in (1,2,3,4,0):
        sums=[0]*9
        for a in data:
            if s and a['set']!=s:continue
            command=a['seq'] if a['type'] in tags else 0
            literal=a['coded']+a['dict']+a['records']
            other=a['rle']+a['seq']-command+a['stock']-a['stockPlain']-a['stockHead']
            direct=a['sparse']+a['plain']+a['storedWire']-3*a['stored']+a['stockPlain']
            head=a['outer']+a['zhead']+3*a['stored']+a['stockHead']
            assert command+literal+other+direct+head==a['packed']
            for i,v in enumerate((command,literal,other,direct,head,a['packed'],a['raw'],int(bool(command)),int(other==0 and command>0))):
                assert v>=0
                sums[i]+=v
        cmd,lit,stock,direct,head,size,raw,frames,exclusive=sums
        own=cmd+lit
        print(s,sums,'own/coded',round(100*own/(own+stock),4) if own+stock else None,
              'own/output',round(100*own/size,4))
elif exp in (1679,1725):
    inv,codec=(1677,1670) if exp==1679 else (1726,1709)
    for a,b,c,d in zip(rows(inv),data,rows(codec),rows(1589)[::4],strict=True):
        assert (a['set'],a['frame'],a['packed'],a['raw'])==tuple(b[k] for k in ('set','frame','packed','raw'))
        assert d['mode']==0 and d['bytes']==c['base'] and c['trial']==b['packed']
        assert b['commands']==c['commands'] and b['copy']==(d['matched'] if b['commands'] else 0)
        assert a['opened']==b['literal'] and a['sparseCopy']==b['sparse']
        assert b['direct']==a['plain']+a['sparse']+a['storedWire']-3*a['stored']+a['stockPlain']
        assert sum(b[k] for k in ('direct','copy','literal','sparse','other'))==b['raw']
    for s in (1,2,3,4,0):
        v=[r for r in data if not s or r['set']==s]
        raw,direct,match,lit,sparse,other,cmds=[sum(r[k] for r in v) for k in ('raw','direct','copy','literal','sparse','other','commands')]
        own=match+lit+sparse
        print(s,raw,direct,match,lit,sparse,other,cmds,own,round(100*own/raw,4),round(100*own/(raw-direct),4) if raw>direct else None)
else:raise ValueError(exp)
