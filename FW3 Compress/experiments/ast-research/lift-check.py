import csv,sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
select='--select' in sys.argv
with (path.parent/('hold1207.csv' if select else 'hold1202.csv')).open() as f:inputs=list(csv.DictReader(f))
assert len(inputs)==(7 if select else 6) and all(len(x['sha256'])==64 for x in inputs)
groups={}
with path.open() as f:
    for row in csv.DictReader(f):
        r={k:float(v) if k.endswith('_us') else int(v) for k,v in row.items()}
        groups.setdefault((r['file'],r['frame']),[]).append(r)
block=4<<20
assert set(groups)=={(i,j) for i,x in enumerate(inputs) for j in range((int(x['bytes'])+block-1)//block)}
for (i,j),rs in groups.items():
    assert [(r['trial'],r['mode']) for r in rs]==[(t,m if t<0 else (m+j+t+i+4)%5) for t in range(-1,10) for m in range(5)]
    assert {r['raw'] for r in rs}=={min(block,int(inputs[i]['bytes'])-j*block)}
    for modes in (((0,),(1,),(2,),(3,4)) if select else ((0,),(1,2),(3,4))):
        assert len({(r['used'],r['seen'],r['packed'],r['prefix'],r['splits']) for r in rs if r['mode'] in modes})==1
    for r in rs:
        if not r['used']:assert r['packed']==rs[0]['packed']+int(bool(r['mode']))
        else:assert r['seen']>=16384 and r['used'] in (3,4)
print(len(groups),'frames',sum(map(len,groups.values())),'verified')
print('name mode active bytes saved enc_ms dec_ms')
for i,x in enumerate(inputs+[{'file':'all'}]):
    frames=[rs for (k,j),rs in groups.items() if i in (k,len(inputs))]
    for m in range(5):
        packed=sum(rs[m]['packed'] for rs in frames)
        if not m:base=packed
        print(x['file'],m,sum(bool(rs[m]['used']) for rs in frames),packed,base-packed,
              *(round(sum(median(r[key] for r in rs if r['mode']==m and r['trial']>=0)
                       for rs in frames)/1000,3) for key in ('encode_us','decode_us')))
for a,b in ((0,2),(0,4),(1,2),(3,4),(1,4)):
    print('wins over',a,'by',b, 'out of',10*len(groups),
          *(sum(rs0[b][key]<rs0[a][key] for rs in groups.values() for t in range(10)
                for rs0 in [{r['mode']:r for r in rs if r['trial']==t}]) for key in ('encode_us','decode_us')))
