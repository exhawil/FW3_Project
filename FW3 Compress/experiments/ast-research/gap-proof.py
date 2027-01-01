import csv,sys
from pathlib import Path
root=Path(sys.argv[1])
def rows(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) for k,v in r.items()} for r in csv.DictReader(f)]
base=rows(1981)
full=rows(1993)
assert len(base)==len(full)==1168
for a,b in zip(base,full):
    assert all(a[k]==b[k] for k in ('set','frame','raw','mode','packed','tag','records'))
    assert b['rejections']==(6 if b['tag']==244 else 0)
for m in (13,18):
    group=[r for r in full if r['mode']==m]
    assert sum(r['raw'] for r in group)==2440000000
    assert sum(r['packed'] for r in group)==(1482970548 if m==13 else 1483558107)
    print(m,'frames',len(group),'packed',sum(r['packed'] for r in group),'rejections',sum(r['rejections'] for r in group))
assert rows(1994)==rows(1985)==[dict(mode=m,frames=96,private=96,rejected=864) for m in (13,18)]
assert rows(1999)==[dict(cases=12288,malformed=24576)]
for old,new in zip([x for x in rows(1984) if x['id']!=198100],rows(1995),strict=True):
    assert all(old[k]==new[k] for k in ('workers','id','frames','packed'))
    assert new['frames']==146 and new['peak']>=new['prePeak'] and new['maxCharge']>=new['preCharge']
    print('peak MiB',new['workers'],new['id'],*[round(x['peak']/2**20,3) for x in (old,new)])
print('guards and cross-reader checks passed')
gateway=rows(2019)
for a,b in zip(gateway,(x for x in full if x['mode']==18),strict=True):
    assert all(a[k]==b[k] for k in ('set','frame','raw','packed','tag'))
assert len(gateway)==584
with (root/'silesia.csv').open(encoding='utf-8-sig') as f:gate=[x for x in csv.DictReader(f) if x['run']=='2020']
for r,w,name in zip(gate,(1,20),('one','multi'),strict=True):
    with (root/'2020'/f'{name}.csv').open(encoding='utf-8-sig') as f:
        x,=csv.DictReader(f)
    assert int(r['threads'])==w and r['codec']=='AST 1989 policy 18'
    assert x['Original size']=='211947520' and x['Filename']=='silesia.tar'
    assert x['Compressed size']==r['bytes']=='67183701'
    assert x['Compression speed']==r['compression_MB_s'] and x['Decompression speed']==r['decompression_MB_s']
print('checked 2019 packet sizes and 2020 desktop CSVs')
