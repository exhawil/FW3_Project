import csv,statistics as stat,sys
rows=list(csv.DictReader(open(sys.argv[1])))
for panel in sorted(set(r["panel"] for r in rows)):
 for workers in ['1','20']:
  group=[i for i in rows if i['panel']==panel and i["workers"]==workers and int(i["round"])>=0]
  if not group:continue
  assert len(set((i["bytes"],i["hash"]) for i in group))==1
  ref=[r for r in group if r['arm']=='134']
  for arm in sorted(set(i['arm'] for i in group)):
   current=[r for r in group if r['arm']==arm]
   assert [r['round'] for r in current]==[r['round'] for r in ref]
   values=[panel,workers,arm,len(current),round(stat.median(float(r['ms']) for r in current),2)]
   for f in ['ms','cycles']:
    diffs=[100*(float(a[f])/float(b[f])-1) for a,b in zip(current,ref)]
    values+=[round(stat.median(diffs),2),sum(d<0 for d in diffs)]
   print(*values)
