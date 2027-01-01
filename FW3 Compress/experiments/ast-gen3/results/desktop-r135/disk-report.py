import csv,statistics as s,sys
r=list(csv.DictReader(open(sys.argv[1])))
for panel in sorted(set(i['panel'] for i in r)):
 a=[i for i in r if i['panel']==panel and int(i['round'])>=0]
 ref=[i for i in a if i['arm']=='134']
 for v in sorted(set(i['arm'] for i in a)):
  b=[i for i in a if i['arm']==v]
  assert [i['round'] for i in ref]==[i['round'] for i in b]
  d=[(float(i['ms'])/float(j['ms'])-1)*100 for i,j in zip(b,ref)]
  print(panel,v,len(d),round(s.median(float(i['ms']) for i in b),2),round(s.median(d),2),sum(i<0 for i in d),round(s.median(int(i['peak']) for i in b)/2**20,1))
