import csv,sys,statistics
rows=list(csv.DictReader(open(sys.argv[1])))
for panel in dict.fromkeys(r['panel'] for r in rows):
 for arm in sorted(set(r['arm'] for r in rows)):
  v=[r for r in rows if r['panel']==panel and r['arm']==arm]
  assert len(v)==5
  a=v[0]
  print(panel,arm,a['count'],a['raw'],a['bytes'],a['stored'],*(round(statistics.median(float(i[t]) for i in v)/len(range(int(a['count']))),2) for t in ('pack_us','unpack_us')))
