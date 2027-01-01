"""Summarize checked, already recorded desktop runs. No codec execution."""
import csv
from pathlib import Path
from statistics import median
import sys

root=Path(__file__).parent/'results'
folder=root/(sys.argv[1] if len(sys.argv)>1 else 'desktop-r6')
assert folder.is_dir()
arms=sys.argv[2] if len(sys.argv)>2 else '03'
assert arms in ('03','35','59','9B','9F')
columns='reference,gen3,enc2_ms,enc3_ms,dec2_ms,dec3_ms' if arms=='03' else 'r6,candidate,r6_pack_ms,pack_ms,r6_unpack_ms,unpack_ms'
if arms=='59':
    columns='r17,candidate,r17_pack_ms,pack_ms,r17_unpack_ms,unpack_ms'
if arms in ('9B','9F'):
    columns='r25,candidate,r25_pack_ms,pack_ms,r25_unpack_ms,unpack_ms'
print('set,workers,'+columns+',paired_enc_pct,paired_dec_pct,enc_wins,dec_wins,process_peak_MiB')
seen={}
digests={}
for f in sorted(folder.glob('*.csv')):
    with f.open(encoding='utf-8-sig') as source:
        rows=list(csv.DictReader(source))
    name,width=f.stem.rsplit('-',1)
    assert len(rows)==10 and all(r['threads']==width for r in rows)
    assert len({r['source'] for r in rows})==1
    assert seen.setdefault(name,rows[0]['source'])==rows[0]['source']
    for r in rows:
        count=sum(int(r.get(k,0)) for k in ['duo','raw_blocks','cycle','linear','pages','repair','direct','linked','bundle'])
        assert count==(int(r['raw'])+4194303)//4194304
        sig=r['wire'],r['bytes']
        assert digests.setdefault((name,r['policy']),sig)==sig
    def arm(policy):
        run=[r for r in rows if int(r['policy'])==policy]
        assert [int(r['trial']) for r in run]==[-1,0,1,2,3]
        assert len({(r['wire'],r['bytes']) for r in run})==1
        return run[1:]
    a,b=(arm(int(c,16)) for c in arms)
    def stats(k):
        x,y=([float(r[k]) for r in t] for t in (a,b))
        return round(median(x),3),round(median(y),3),round(median((j/i-1)*100 for i,j in zip(x,y)),2),sum(j<i for i,j in zip(x,y))
    e=stats('pack_ms')
    d=stats('unpack_ms')
    peak=round(max(int(r['peak_ws']) for r in rows)/1048576,1)
    print(name,width,a[0]['bytes'],b[0]['bytes'],*e[:2],*d[:2],e[2],d[2],e[3],d[3],peak,sep=',')
assert all((folder/f'{n}-{w}.csv').is_file() for n in ('synth','01-easy','02-medium','03-hard','04-random') for w in (1,20))
