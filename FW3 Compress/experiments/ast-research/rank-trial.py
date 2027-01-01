"""Validate the lab wrapper, all route choices and the time charged for training."""
from pathlib import Path
import csv,sys
path=Path(sys.argv[1])
with (path.parent/"1190.csv").open() as f:
    gold={(r['set'],int(r['frame'])):r for r in csv.DictReader(f) if r['mode']=='0'}
assert len(gold)==584
stream=path.stem=="1193"
prefix=[1,4353,4353,4353,2305,2305,1281] if stream else [1,513,4097,4353,65537,2305,1281]
table={}
with path.open() as f:
    for r in csv.DictReader(f):
        k=r['set'],int(r['frame'])
        g=gold[k]
        assert r['route']==g['route'] and r['raw']==g['raw']
        m=int(r['mode'])
        assert (k,m) not in table and int(r['prefix'])==prefix[m]
        assert int(r['packed'])>prefix[m]
        assert (float(r['train_us'])>0)==(m!=0 and not stream)
        if not m:assert int(r['packed'])==int(g['packed'])+1
        table[k,m]=r
assert list(table)==[(k,m) for k,g in gold.items() for m in
                     ([0] if g['route']=='42' else [(k[1]+i)%len(prefix) for i in range(len(prefix))])]
def summary(label,keys):
    base=sum(int(gold[k]['packed']) for k in keys)
    for m in range(len(prefix)):
        rows=[table[k,0 if gold[k]['route']=='42' else m] for k in keys]
        def total(field):return sum(float(r[field]) for r in rows)
        n=int(total('packed'))
        train=total('train_us')/1000
        work=total('encode_us')/1000
        wins=sum(int(gold[k]['packed'])>int(r['packed']) for k,r in zip(keys,rows))
        print(label,m,n,base-n,int(total('prefix')),wins,len(rows),*(round(x,2) for x in (train,work,train+work,total('decode_us')/1000)))
print('group mode packed saved prefix wins frames train_ms enc_ms combined_ms dec_ms')
for name in ('01-easy','02-medium','03-hard','74','77','243'):
    summary(name,[k for k,g in gold.items() if name in (k[0],g['route'])])
summary('total',list(gold))
print('independent frame oracle saving',sum(int(g['packed'])-min(int(table[k,m]['packed']) for m in range(1 if g['route']=='42' else len(prefix))) for k,g in gold.items()))
