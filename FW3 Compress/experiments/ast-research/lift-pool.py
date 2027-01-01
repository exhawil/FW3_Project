import csv,sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
def read(file):
    with file.open() as f:
        for r in csv.DictReader(f):
            yield {k:v if k=='set' else float(v) if '.' in v else int(v) for k,v in r.items()}
select='--select' in sys.argv
methods=[0,4,10] if select else [0,3,4]
ref={(r['mode'],r['frame']):r for r in read(path.parent/('1206.csv' if select else '1201.csv')) if r['set']=='02-medium'}
assert len(ref)==146*(8 if select else 5)
groups={}
for r in read(path):
    q=ref[r['mode'],r['frame']]
    for k in ('raw','packed','prefix'):assert r[k]==q[k],(k,r,q)
    groups.setdefault((r['workers'],r['trial'],r['mode']),[]).append(r)
assert list(groups)==[(w,t,methods[(j+t+1)%3]) for w in (1,20) for t in range(-1,6) for j in range(3)]
for rows in groups.values():
    assert [r['frame'] for r in rows]==list(range(146)) and sum(r['raw'] for r in rows)==610000000
    assert len({(r['encode_us'],r['decode_us'],r['peak']) for r in rows})==1
print('verified',sum(map(len,groups.values())))
for w in (1,20):
    print('workers',w,'peak MiB',round(max(g[0]['peak'] for (j,t,m),g in groups.items() if w==j)/(1<<20),1))
    for key in ('encode_us','decode_us'):
        ref=[groups[w,t,0][0][key] for t in range(6)]
        for m in methods:
            data=[groups[w,t,m][0][key] for t in range(6)]
            print(key,m,'ms min med max',*(round(x/1000,3) for x in (min(data),median(data),max(data))),
                  'change %',round(100*(median(data)/median(ref)-1),2),'wins',sum(b<a for a,b in zip(ref,data)))
        if select:
            old=[groups[w,t,4][0][key] for t in range(6)]
            print('10 vs 4',key,'change %',round(100*(median(data)/median(old)-1),2),
                  'wins',sum(b<a for a,b in zip(old,data)))
