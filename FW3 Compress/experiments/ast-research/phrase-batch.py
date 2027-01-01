import csv,sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))
base={(int(r['set']),int(r['frame'])):r for r in read(path.with_name('1732.csv'))}
if len(sys.argv)>2:
    lines=[]
    for line in Path(sys.argv[2]).read_text(encoding='utf-8-sig').splitlines():
        if line.startswith('group,'):
            section=int(line[6:8])
        elif line.startswith('layout,'):
            if not lines:lines.append('set,'+line)
            else:assert lines[0]=='set,'+line
        else:lines.append(str(section)+','+line)
    with path.open('w',encoding='ascii') as f:f.write('\n'.join(lines)+'\n')
rows=read(path)
assert len(rows)==14016
it=iter(rows)
wall={}
for s in (1,2):
    for layout,n in [('single',4),('parallel',6)]:
        for t in range(-1,n):
            for j in (0,1):
                m=(j+max(t,0))%2
                for op in ('e','d'):
                    times=set()
                    for i in range(146):
                        r=next(it)
                        a=base[s,i]
                        assert (int(r['set']),r['layout'],int(r['trial']),int(r['mode']),int(r['codec']),r['op'],int(r['frame']))==(s,layout,t,m,[1709,1732][m],op,i)
                        assert r['packed']==a[('base','trial')[m]] and r['raw']==a['raw']
                        assert int(r['cycles'])>0 and 0<=int(r['worker'])<(1 if layout=='single' else 20)
                        times.add(float(r['wall']))
                    assert len(times)==1
                    wall[t,m,op]=times.pop()
        for op in ('e','d'):
            x,y=[[wall[t,m,op] for t in range(n)] for m in (0,1)]
            d=[100*(b/a-1) for a,b in zip(x,y)]
            print(s,layout,op,*[round(median(v),3) for v in (x,y,d)],sum(z<0 for z in d),n)
print('restores',len(rows)//2)
