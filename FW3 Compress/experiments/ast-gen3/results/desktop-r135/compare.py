import csv,statistics as stat,sys
r=list(csv.DictReader(open(sys.argv[1])))
repeat=len(r)==144
n=9 if repeat else 4
for panel in sorted(set(i['set'] for i in r)):
 for workers in (['20'] if repeat else ['1','20']):
  sample=[i for i in r if i['set']==panel and i['workers']==workers]
  assert len(sample)==4*n
  assert len(set((i['hash'],i['bytes']) for i in sample))==1
  a,b=([i for i in sample if i['arm']==arm and i['iteration']!='0'] for arm in ['134','137'])
  assert len(a)==2*(n-1) and [(i['pair'],i['iteration']) for i in a]==[(i['pair'],i['iteration']) for i in b]
  line=[panel,workers,sample[0]['bytes']]
  for field in ('pack_ms','unpack_ms'):
   x,y=([float(i[field]) for i in group] for group in (a,b))
   line += [round(stat.median(x),2),round(stat.median(y),2),round(stat.median((v/u-1)*100 for u,v in zip(x,y)),2),sum(i<j for i,j in zip(y,x))]
  print(*line)
assert len(r) in (128,144)
