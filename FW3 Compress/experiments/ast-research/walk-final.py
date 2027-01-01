import csv,sys
from pathlib import Path
from statistics import median
p=Path(sys.argv[1])
def rows(f):
    with f.open() as h:
        yield from csv.DictReader(h)
ref={(r['set'],r['frame']):r for r in rows(p.parent/'1191.csv')}
files=list(rows(p.parent/'hold1212.csv'))
assert len(ref)==584 and len(files)==8
dev={};hold={}
for r in rows(p):
    assert float(r['base_us'])>0 and float(r['fixed_us'])>0
    if r['group'].startswith('file'):
        hold.setdefault((int(r['group'][4:]),int(r['frame'])),[]).append(r)
    else:
        k=r['group'],r['frame']
        assert r['trial']=='-1' and k not in dev
        assert all(r[field]==ref[k][field] for field in ('raw','route','packed'))
        dev[k]=r
assert dev.keys()==ref.keys()
assert sum(int(r['raw']) for r in dev.values())==2440000000
assert sum(int(r['packed']) for r in dev.values())==1493502341
block=4194304
assert set(hold)=={(i,j) for i,f in enumerate(files) for j in range((int(f['bytes'])+block-1)//block)}
for (i,j),rs in hold.items():
    assert [int(r['trial']) for r in rs]==list(range(-1,8))
    assert len({(r['packed'],r['route']) for r in rs})==1
    assert {int(r['raw']) for r in rs}=={min(block,int(files[i]['bytes'])-block*j)}
print('dev',len(dev),'hold',len(hold),'pairs',len(dev)+sum(map(len,hold.values())))
for i,file in enumerate(files+[{'file':'all'}]):
    data=[rs for (j,f),rs in hold.items() if j==i or i==len(files)]
    a,b=[sum(median(float(r[k]) for r in rs[1:]) for rs in data)/1000 for k in ('base_us','fixed_us')]
    print(file['file'],sum(int(rs[0]['raw']) for rs in data),round(a,3),round(b,3),
          round(100*(b/a-1),2),sum(float(r['fixed_us'])<float(r['base_us']) for rs in data for r in rs[1:]),len(data)*8)
for w in (1,20):
    traces=list(rows(p.parent/'1211'/f'w{w}.csv'))
    print(w,'peak process MiB',round(max(int(r['peak']) for r in traces)/2**20,2))
    buckets={}
    for r in traces:
        if r['set']!='medium' or r['op']!='e' or int(r['trial'])<0 or r['core']!=r['finish']:continue
        k=r['eff'],r['tag'],r['frame']
        buckets.setdefault(k,[[],[]])[int(r['method'])].append(int(r['cycles']))
    for eff,tag in sorted({k[:2] for k in buckets}):
        pairs=[100*(median(b)/median(a)-1) for (c,t,f),(a,b) in buckets.items()
               if (c,t)==(eff,tag) and min(len(a),len(b))>=2]
        if pairs:print('class',eff,'tag',tag,'frames',len(pairs),'median cycles delta %',round(median(pairs),2))
