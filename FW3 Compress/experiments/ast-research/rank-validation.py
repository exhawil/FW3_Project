import csv,sys
from statistics import median
with open(sys.argv[1]) as f:
    rows=[{k:float(v) if k.endswith("_us") else int(v) for k,v in row.items()} for row in csv.DictReader(f)]
sizes=[7487681,32361044,12023100,13151736,10362880]
names=['System.Runtime.xml','HBATANG.TTF','korwbrkr.lex','ntoskrnl.exe','twinui.pcshell.dll']
block=4194304
frames=[(i,b) for i,n in enumerate(sizes) for b in range((n+block-1)//block)]
assert [(r['file'],r['frame'],r['trial'],r['method']) for r in rows]==[
        (i,b,t,(j+t+1+b)%3) for i,b in frames for t in range(-1,6) for j in range(3)]
summary={}
for i,b in frames:
    a=[r for r in rows if r['file']==i and r['frame']==b]
    assert {r['raw'] for r in a}=={min(block,sizes[i]-block*b)}
    assert len({r['route'] for r in a})==1
    for mode in range(3):
        group=[r for r in a if r['method']==mode]
        assert len({r['packed'] for r in group})==1
        summary[i,b,mode]=(group[0]['packed'],*(median(r[k] for r in group if r['trial']>=0)/1000
                                              for k in ('encode_us','decode_us')))
for i,name in enumerate(names+['all']):
    for mode in range(3):
        vals=[summary[j,b,mode] for j,b in frames if j==i or name=='all']
        n,e,d=map(sum,zip(*vals))
        if mode==0:ref=n,e,d
        print(name,mode,n,round(e,3),round(d,3),ref[0]-n,round(100*(e/ref[1]-1),2),round(100*(d/ref[2]-1),2))
