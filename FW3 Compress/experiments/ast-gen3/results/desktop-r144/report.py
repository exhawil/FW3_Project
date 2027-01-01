import csv,statistics as st,sys
r=list(csv.DictReader(open(sys.argv[1])))
arms=sorted({x['arm'] for x in r})
assert '140' in arms
for panel in sorted({x['set'] for x in r}):
 for w in sorted({x['workers'] for x in r}):
  group=[x for x in r if x['set']==panel and x['workers']==w]
  assert group and len({(x['hash'],x['bytes']) for x in group})==1,(panel,w)
  if 'input' in group[0]:assert len({(x['input'],x['raw']) for x in group})==1
  def data(arm):
   return [x for x in group if x['arm']==arm and x['iteration']!='0']
  a=data('140')
  def order(rows):return [(int(x['pair']),int(x['iteration'])) for x in rows]
  assert len(a)==len(set(order(a))) and {x['pair'] for x in a}=={'0','1'}
  for arm in arms:
   b=data(arm)
   assert order(a)==order(b)
   row=[panel,w,arm,len(b),b[0]['bytes']]
   for col in ('pack_ms','unpack_ms'):
    x,y=([float(v[col]) for v in z] for z in (a,b))
    row+=[round(st.median(y),2),round(st.median((j/i-1)*100 for i,j in zip(x,y)),2),sum(i>j for i,j in zip(x,y))]
   if 'peak' in b[0]:row+=[round(st.median(int(x['peak']) for x in b)/2**20,2)]
   print(*row)
