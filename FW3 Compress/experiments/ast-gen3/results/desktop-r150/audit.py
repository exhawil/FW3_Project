import csv,collections,sys
r=list(csv.DictReader(open(sys.argv[1])))
for k in sorted({(x['set'],int(x['range'])) for x in r}):
 g=[x for x in r if (x['set'],int(x['range']))==k]
 diff=[int(x['base'])-int(x['trial']) for x in g]
 print(k,len(g),sum(int(x['after'])-int(x['before']) for x in g),sum(int(x['linked'])-int(x['countBytes']) for x in g),sum(diff),min(diff),max(diff),sum(d>0 for d in diff),sum(d<0 for d in diff))
