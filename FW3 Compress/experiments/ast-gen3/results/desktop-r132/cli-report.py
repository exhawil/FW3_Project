import sys,statistics as s,csv
r=list(csv.DictReader(open(sys.argv[1])))
for panel in list(dict.fromkeys(i['panel'] for i in r))+['real']:
 sel=[i for i in r if i['panel']==panel or (panel=='real' and i['panel'].startswith('real'))]
 if not sel:continue
 ref=[i for i in sel if i['version']=='127']
 for v in sorted(set(i['version'] for i in sel)):
  vs=[i for i in sel if i['version']==v]
  assert [(i['case'],i['round']) for i in vs]==[(i['case'],i['round']) for i in ref]
  rows=[i for i in vs if i['round']=='0']
  a=[panel,v,len(rows),sum(int(i['bytes']) for i in rows),sum(int(i['size']) for i in rows)]
  for t in ('pack_ms','unpack_ms'):
   x=[float(i[t]) for i in vs]
   d=[xi-float(ri[t]) for xi,ri in zip(x,ref)]
   a+=[round(s.median(x),3),round(s.median(d),3),sum(y<0 for y in d)]
  print(*a)
