import csv,sys
from pathlib import Path
from statistics import median

path=Path(sys.argv[1])
def read(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
active={r['frame'] for r in read(1833) if r['set']==2 and r['policy']==1 and r['probes']}
assert len(active)==94
base=[r for r in read(1834) if r['set']==2 and r['mode']==1 and r['pass']==0]
assert len(base)==146
data=read(path.stem)
it=iter(data)
allrows={}
for r in base:
    i=r['frame']
    for t in range(3):
        for j in range(8):
            a=next(it)
            m=(i+3*t+(7-j if t==1 else j))%8
            assert (a['frame'],a['mode'],a['set'],a['pass'],a['raw'])==(i,m,2,t,r['raw'])
            assert a['ns']>=a['slot']>0 and min(a['cycles'],a['decode'])>0
            assert a['changed'] in (0,1)
            if i not in active or not m:
                assert not a['changed']
                assert all(a[k]==r[k] for k in ('packed','visited','commands','residual','sections'))
            if not a['changed']:assert a['packed']==r['packed']
            if t:assert all(a[k]==allrows[i,m,0][k] for k in ('packed','changed','commands','visited','sections','residual'))
            allrows[i,m,t]=a
assert next(it,None) is None
print('rows',len(data),'count',len(active),'baseline',sum(r['packed'] for r in base))
for m in range(8):
    d=[allrows[r['frame'],m,0]['packed']-r['packed'] for r in base]
    print(m,sum(d),sum(x<0 for x in d),sum(x>0 for x in d),sum(allrows[i,m,0]['changed'] for i in active),
          sum(allrows[i,m,0]['commands']-allrows[i,0,0]['commands'] for i in active),
          *[round(sum(median(allrows[i,m,t][k] for t in range(3)) for i in active)/1e6,3)
            for k in ('slot','ns','cycles','decode')])
