import csv,sys
from pathlib import Path
from statistics import median

path=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
if len(sys.argv)>2:
    lines=[]
    for line in Path(sys.argv[2]).read_text(encoding='utf-8-sig').splitlines():
        if line.startswith('group,'):section=int(line[6:8])
        elif line.startswith('layout,'):
            if not lines:lines.append('set,'+line)
            else:assert lines[0]=='set,'+line
        else:lines.append(str(section)+','+line)
    path.write_text('\n'.join(lines)+'\n',encoding='ascii')
base=read(path.with_name('1765.csv'))
data=read(path)
assert len(data)==2*13*3*2*146
it=iter(data)
perms=((0,1,2),(1,2,0),(2,0,1),(2,1,0),(0,2,1),(1,0,2))
candidate=int(next(a for a in data if a['mode']=='2')['codec'])
assert candidate in (1817,1818)
print('candidate',candidate)
for s in (1,2):
    runs={}
    for t in range(-1,12):
        for m in perms[0 if t<0 else t if t<6 else 11-t]:
            for op in ('e','d'):
                a=[next(it) for i in range(146)]
                for i,r in enumerate(a):
                    ref=base[146*(s-1)+i]
                    assert (r['set'],r['frame'],r['raw'],r['packed'])==tuple(ref[k] for k in ('set','frame','raw','packed'))
                    assert r['layout']=='parallel' and r['op']==op
                    assert (int(r['trial']),int(r['mode']),int(r['codec']))==(t,m,(1765,1765,candidate)[m])
                    assert 0<=int(r['worker'])<20 and int(r['cycles'])>0
                assert len({r['wall'] for r in a})==1
                runs[op,t,m]=(float(a[0]['wall']),sum(int(r['cycles']) for r in a)/1e6)
    for op in ('e','d'):
        for k in (0,1):
            v=[[runs[op,t,m][k] for m in range(3)] for t in range(12)]
            delta=[100*(2*z/(x+y)-1) for x,y,z in v]
            noise=[100*abs(2*(x-y)/(x+y)) for x,y,z in v]
            print(s,op,('ms','Mcycles')[k],*[round(median(a),3) for a in zip(*v)],
                  'paired',round(median(delta),3),'wins',sum(x<0 for x in delta),
                  'AA spread',round(median(noise),3),'both',sum(z<min(x,y) for x,y,z in v))
print('restores',len(data)//2)
