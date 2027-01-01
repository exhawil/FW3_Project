import sys,csv
from pathlib import Path
from statistics import median
from collections import defaultdict
for p in sorted(Path(sys.argv[1]).glob('*.csv')):
    arms=defaultdict(lambda:defaultdict(list))
    for r in csv.DictReader(p.open()):
        arms[int(r['arm'])][int(r['pos'])].append(r)
    print(p.stem,len(arms[0]))
    def total(arm,key):return sum(int(rows[0][key]) for rows in arm.values())
    for i,arm in sorted(arms.items()):
        assert arm.keys()==arms[0].keys()
        for pos,rows in arm.items():
            if i==1:assert rows[0]['wire']==arms[0][pos][0]['wire']
            assert len(set(r['wire'] for r in rows))==1 and len(rows)==len(arms[0][pos])
            assert [int(r['trial']) for r in rows]==list(range(-1,len(rows)-1))
        delta=[int(v[0]['bytes'])-int(arms[0][pos][0]['bytes']) for pos,v in arm.items()]
        times=[sum(median(float(r[k]) for r in rows[1:]) for rows in arm.values())/1000 for k in ('pack_us','unpack_us')]
        print(i,total(arm,'bytes'),sum(delta),total(arm,'records'),sum(x<0 for x in delta),sum(x>0 for x in delta),min(delta),max(delta),*[round(t,3) for t in times])
