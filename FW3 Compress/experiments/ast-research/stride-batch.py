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
engines={1747:[1709,1732,1746],1761:[1709,1746,1758],1768:[1758,1765,1766],1779:[1709,1758,1765],1785:[1765,1781,1782],1807:[1765,1803,1804],1821:[1765,1817,1818],1839:[1818,1835,1836]}[int(path.stem)]
assert len(rows)==19272
it=iter(rows)
wall={}
for s in (1,2):
    for layout,n in [('single',3),('parallel',6)]:
        for t in range(-1,n):
            for j in (0,1,2):
                m=(j+max(t,0))%3
                for op in ('e','d'):
                    times=set()
                    for i in range(146):
                        r=next(it)
                        a=base[s,i]
                        assert (int(r['set']),r['layout'],int(r['trial']),int(r['mode']),int(r['codec']),r['op'],int(r['frame']))==(s,layout,t,m,engines[m],op,i)
                        assert r['packed']==a['base' if engines[m]==1709 else 'trial'] and r['raw']==a['raw']
                        assert int(r['cycles'])>0 and 0<=int(r['worker'])<(1 if layout=='single' else 20)
                        times.add(float(r['wall']))
                    assert len(times)==1
                    wall[t,m,op]=times.pop()
        for op in ('e','d'):
            x,y,z=[[wall[t,m,op] for t in range(n)] for m in (0,1,2)]
            def pair(arm):
                d=[100*(b/a-1) for a,b in zip(arm,z)]
                return round(median(d),3),sum(v<0 for v in d)
            print(s,layout,op,*[round(median(v),3) for v in (x,y,z)],pair(x),pair(y),n)
            if int(path.stem) in (1768,1785,1807,1821,1839):
                d=[100*(b/a-1) for a,b in zip(x,y)]
                print('middle vs first',round(median(d),3),sum(v<0 for v in d))
print('restores',len(rows)//2)
