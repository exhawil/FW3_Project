import csv,sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))
run=int(path.stem)
inventory={1869:1868,1871:1868,1877:1876,1880:1879,1882:1881,1884:1883,1891:1890,1895:1894,1901:1900,1912:1911,1921:1920,1941:1940,1953:1951}[run]
base={(int(r['set']),int(r['frame'])):r for r in read(path.with_name(f'{inventory}.csv'))}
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
engines=({1921:1911,1941:1929,1953:1929}.get(run,1860),inventory)
assert len(rows)==2*12*2*2*146
it=iter(rows)
wall={}
for s in (1,2):
    for layout,n in (('single',4),('parallel',6)):
        for t in range(-1,n):
            for j in (0,1):
                m=(j+max(t,0))%2
                for op in ('e','d'):
                    a=[next(it) for _ in range(146)]
                    for i,r in enumerate(a):
                        assert (int(r['set']),r['layout'],int(r['trial']),int(r['mode']),int(r['codec']),r['op'],int(r['frame']))==(s,layout,t,m,engines[m],op,i)
                        ref=base[s,i]
                        assert r['packed']==ref['packed' if m or 'identical' in ref else 'control'] and r['raw']==ref['raw']
                        assert int(r['cycles'])>0 and 0<=int(r['worker'])<(1 if layout=='single' else 20)
                        if layout=='single':assert r['cpu']==r['end_cpu']=='0'
                    assert len({r['wall'] for r in a})==1
                    wall[t,m,op]=float(a[0]['wall']),sum(int(r['cycles']) for r in a)/1e6
        for op in ('e','d'):
            for k in (0,1):
                x,y=[[wall[t,m,op][k] for t in range(n)] for m in (0,1)]
                d=[100*(b/a-1) for a,b in zip(x,y)]
                print(s,layout,op,['ms','Mc'][k],round(median(x),3),round(median(y),3),round(median(d),3),sum(v<0 for v in d),n)
print('restores',len(rows)//2)
