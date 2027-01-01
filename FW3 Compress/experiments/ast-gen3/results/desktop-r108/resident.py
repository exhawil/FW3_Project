from pathlib import Path
import csv
from statistics import median
d=Path(__file__).parent/'pages'
def table(name):
    with (d/(name+'.csv')).open() as f:return list(csv.DictReader(f))
times,storage=map(table,['times','storage'])
assert len(times)==len(storage)==10
assert len({(r['buffers'],r['pages']) for r in storage})==1
for arm in ['0','1']:
    sizes=[int(s['resident']) for t,s in zip(times,storage) if t['arm']==arm and int(t['trial'])>=0]
    assert len(sizes)==4
    print(arm,storage[0]['buffers'],sizes,median(sizes),median(sizes)/256,'MiB')
