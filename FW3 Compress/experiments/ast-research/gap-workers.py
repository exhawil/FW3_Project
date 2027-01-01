from pathlib import Path
from statistics import median
import csv,sys
root=Path(__file__).resolve().parent/'results'
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
run=int(sys.argv[1]);assert 2000<=run<=2008
s={2005:7,2006:8,2007:3,2008:5}.get(run,3 if run==2000 else run-1996)
if s<6:
    base=read(1989 if s==3 else 1991)
    base=[x for x in base if x['layout']=='single' and x['trial']=='0' and x['mode']=='0' and x['op']=='d']
else:
    source=read(1981)
    groups=[iter([x for x in source if int(x['set'])==k and x['mode']=='18']) for k in (4,2)]
    base=[]
    for j in range(128):
        r=next(groups[int((s==7 and j%4==3) or (s==8 and j>=96))])
        base.append(dict(set=str(s),frame=str(j),raw=r['raw'],packed=r['packed']))
n=len(base)
assert n==(146 if s==3 else 62 if s==5 else 128)
if len(sys.argv)>2:
    with Path(sys.argv[2]).open(encoding='utf-8-sig') as f:
        assert next(f).startswith(f'group,0{s}-')
        header=next(f)
        with (root/f'{run}.csv').open('w',encoding='ascii') as out:
            out.write('set,width,'+header)
            for group in range(52):
                lines=[next(f) for _ in base]
                mark,t,m,w=next(f).strip().split(',')
                assert mark=='width' and all(line.split(',')[1:3]==[t,m] for line in lines)
                for line in lines:out.write(f'{s},{w},'+line)
            assert next(f,None) is None
it=iter(read(run))
order=((0,1,3,2),(1,2,0,3),(2,3,1,0),(3,0,2,1))
stats={}
widths=(20,7,20,20) if run>=2005 else (20,14,10,7)
if s==3:sparse={int(f['frame']) for f in read(1981) if f['mode']=='18' and f['set']=='3' and f['tag'] in ('139','244')}
elif s==5:sparse={int(f['frame']) for f in base if f['tag'] in ('139','244')}
else:sparse={j for j in range(128) if not ((s==7 and j%4==3) or (s==8 and j>=96))}
for t in range(-1,12):
    for m in order[max(0,t)%4]:
        rows=[next(it) for _ in base]
        w=widths[m]
        for b,x in zip(base,rows):
            assert all(x[k]==b[k] for k in ('set','frame','raw','packed'))
            if s<6:assert x['tag']==b['tag']
            assert (x['layout'],int(x['trial']),int(x['mode']),int(x['codec']),x['op'],int(x['width']))==('shared',t,m,1989,'d',w)
            assert 0<=int(x['worker'])<w and int(x['cycles'])>0
            if run>=2005 and m>=2 and int(x['frame']) in sparse:assert int(x['worker'])<7
            assert 0<=float(x['plan'])<=float(x['start'])<=float(x['stop'])<=float(x['wall'])
        assert len({x['wall'] for x in rows})==1
        if t>=0:stats[t,m]=float(rows[0]['wall']),sum(int(x['cycles']) for x in rows)/1e6,float(rows[0]['plan'])
assert next(it,None) is None
for m,w in enumerate(widths):
    print(run,m,w,*[round(median(stats[t,m][k] for t in range(12)),4) for k in range(3)],end=' ')
    for k in range(2):
        d=[100*(stats[t,m][k]/stats[t,0][k]-1) for t in range(12)]
        print(round(median(d),3),sum(x<0 for x in d),end=' ')
    print()
print('restores',52*n)
