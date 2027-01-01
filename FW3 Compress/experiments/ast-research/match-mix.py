import csv,sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))
run=int(path.stem)
inventory=1860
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
engines={1907:(1860,1894,1900),1910:(1894,19091,19092),1927:(19260,19261,19262,19263),
         1930:(1911,1920,1928,1929),1931:(1911,1920,1928,1929),1958:(19570,19571,19574,19575),
         1971:(19711,19705,19706,19707),1982:(198100,198101,198113,198118)}[run]
if run==1982:
    sizes={(s,i,m):int(r['packed']) for (s,i),r in base.items() for m in range(4)}
    for r in read(path.with_name('1979.csv')):
        m=int(r['mode'])
        if m<4 and r['trial']=='0':sizes[3,int(r['frame']),m]=int(r['packed'])
if run==1971:
    sizes={}
    for r in read(path.with_name('1959.csv')):
        k=int(r['set']),int(r['frame'])
        assert r['control']==base[k]['packed']
        for m in range(4):sizes[k+(m,)]=int(r['packed' if m<2 else 'control'])
    for r in read(path.with_name('1965.csv')):
        if r['mode'] in ('6','7') and r['trial']=='0':
            sizes[int(r['set']),int(r['frame']),int(r['mode'])-4]+=int(r['wire'])-int(r['source'])
if run==1958:
    sizes={}
    for m,test in ((0,1929),(2,1951),(3,1959)):
        for r in read(path.with_name(f'{test}.csv')):
            sizes[int(r['set']),int(r['frame']),m]=int(r['packed'])
    for (s,i),r in base.items():sizes[s,i,1]=int(r['packed'])
    for r in read(path.with_name('1948.csv')):
        if r['mode']=='1' and r['trial']=='0':
            sizes[int(r['set']),int(r['frame']),1]+=int(r['wire'])-int(r['source'])
if run in (1927,1930,1931,1958,1971,1982):
    perms=((0,1,3,2),(1,2,0,3),(2,3,1,0),(3,0,2,1))
    ops=('e','d') if run in (1931,1958,1971,1982) else ('d',)
    pairs=((0,1),(0,2),(0,3)) if run==1927 else ((0,1),(0,2),(0,3),(2,3),(1,3))
    if run==1958:pairs=((0,1),(0,2),(0,3),(1,2),(2,3))
    if run==1971:pairs=((0,1),(1,2),(1,3),(2,3))
    layouts=(('single',8),('parallel',8))
else:
    perms=((0,1,2),(1,2,0),(2,0,1),(2,1,0),(0,2,1),(1,0,2))
    ops=('e','d')
    pairs=((0,1),(0,2),(2,1))
    layouts=(('single',6),('parallel',12))
assert len(rows)==2*sum(n+1 for _,n in layouts)*len(engines)*len(ops)*146
it=iter(rows)
for s in ((3,4) if run==1982 else (1,2)):
    for layout,n in layouts:
        wall={}
        for t in range(-1,n):
            for m in perms[0 if t<0 else t if t<len(perms) else 2*len(perms)-1-t]:
                for op in ops:
                    a=[next(it) for _ in range(146)]
                    for i,r in enumerate(a):
                        assert (int(r['set']),r['layout'],int(r['trial']),int(r['mode']),int(r['codec']),r['op'],int(r['frame']))==(s,layout,t,m,engines[m],op,i)
                        assert r['raw']==base[s,i]['raw']
                        if run in (1958,1971,1982):assert int(r['packed'])==sizes[s,i,m]
                        else:assert r['packed']==base[s,i]['packed']
                        assert int(r['cycles'])>0 and 0<=int(r['worker'])<(1 if layout=='single' else 20)
                        if layout=='single':assert r['cpu']==r['end_cpu']=='0'
                    assert len({r['wall'] for r in a})==1
                    wall[t,m,op]=float(a[0]['wall']),sum(int(r['cycles']) for r in a)/1e6
        for op in ops:
            for k,unit in enumerate(('ms','Mcycles')):
                raw=[[wall[t,m,op][k] for t in range(n)] for m in range(len(engines))]
                print(s,layout,op,unit,'medians',*[round(median(v),3) for v in raw])
                for lo,hi in pairs:
                    d=[100*(b/a-1) for a,b in zip(raw[lo],raw[hi])]
                    print(s,layout,op,unit,f'{hi}/{lo}',round(median(d),3),sum(x<0 for x in d),n)
assert next(it,None) is None
print('restores',len(rows)//len(ops))
