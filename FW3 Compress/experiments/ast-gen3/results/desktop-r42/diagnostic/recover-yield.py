import csv,sys
from statistics import median as m
from collections import defaultdict
d=defaultdict(list)
for r in csv.DictReader(open(sys.argv[1])):
    d[int(r['group']),int(r['lane'])].append(r)
print("group,lane,kb,largest,count,parents,move_kb,saved,enc_us_delta,dec_us_delta")
for (g,l),rows in d.items():
    r=rows[0]
    a,b=([t for t in rows if t['linked']==i and t['trial']!='-1'] for i in '01')
    for items in [a,b]:
        assert len(items)==4 and len(set(t['wire'] for t in items))==1
    def delta(k):
        return round(m(float(v[k])-float(u[k]) for u,v in zip(a,b)))
    print(g,l,int(r['removed'])//1024,int(r['largest'])//1024,r['count'],r['parents'],int(r['move'])//1024,-delta('wire'),delta('pack_us'),delta('unpack_us'),sep=',')
