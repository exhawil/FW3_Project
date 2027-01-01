from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
old=lab.parent/'desktop-r558'
source=(lab.parent/'desktop-r329/report.py').read_text()
exec(source[source.index('def read('):source.index("if __name__")].replace('491,490,492','604,606,607,608'))
exec(source[source.index('    def total('):source.index('    for w in forward:',source.index('    def total('))].replace('    def total','def total'))
def prior(p,w=20):
    return next(r for d in (604,606,607,608) if (old/f'D{d}/{p}-{w}.csv').exists() for r in read(old/f'D{d}/{p}-{w}.csv') if r['arm']=='1')
def profile():
    groups=[]
    for p in 'original 01-easy 02-medium 03-hard 04-random libraries managed fonts images components wow programs drivers late legacy32 jumbo repository inf raster ttc'.split():
        r=read(lab/f'D622/{p}-20.csv')
        assert len(r)==8 and all(sig(x)==sig(prior(p)) and int(x['kind'])==j for j,x in enumerate(r))
        groups.append((p,r))
    groups.append(('all',[{k:sum(int(r[i][k]) for _,r in groups) for k in 'blocks input parse write'.split()} for i in range(8)]))
    for p,r in groups:
        def t(i,j,key):return sum(int(x[key]) for x in r[i:j])
        def cost(i,j):return t(i,j,'parse')+t(i,j,'write')
        print(p,*[round(x,2) for x in (t(0,6,'input')/1e6,t(0,1,'input')/1e6,cost(0,1)/1e6,cost(0,4)/1e6,t(0,6,'parse')/1e6,t(0,6,'write')/1e6,cost(6,7)/1e6,cost(6,8)/1e6)])
if __name__=='__main__':
    profile()
    dev='03-hard original 02-medium libraries fonts 01-easy'.split()
    def grid(d,pool,w,n,arms):
        g={p:test(d,p,w,n,arms) for p in pool}
        for p,h in g.items():
            print(p,'savings',*[h[0][0]['bytes']-v[0]['bytes'] for v in h.values()])
        for a in range(1,len(arms)):total(list(g.values()),a)
        return g
    stride=grid(623,dev,20,2,'012345678')
    dense=grid(624,dev,20,2,'876543210')
    panels='03-hard original 02-medium libraries fonts 01-easy managed repository jumbo components wow drivers'.split()
    pace=grid(625,panels,20,6,'01')
    for p in dev:assert sig(dense[p][2][0])==sig(pace[p][1][0])
    serial=grid(632,'original fonts 02-medium libraries managed'.split(),1,3,'10')
    for d in (628,630):
        r=read(lab/f'D{d}/check.csv')
        assert len(r)==78
        for i,v in enumerate(r):
            n=int(v['n'])
            assert int(v['arm'])==i%2
            assert (v['tag']=='1')==(n<4096)
            assert int(v['old'])==int(n>=4096)
            assert int(v['new'])==int(n>=4096 or d==630)
            assert int(v['bytes'])>10
        assert sum(v['tag']=='1' for v in r)==36
    for d,totals in [(629,[239,89,956,1195]),(631,[16380,49140,147420])]:
        r=read(lab/f'D{d}/check.csv')
        assert len(r)==1 and list(map(int,r[0].values()))==totals
        print('verified',d,totals)
    strict=grid(633,'01-easy 02-medium 03-hard 04-random original libraries managed fonts repository jumbo inf images'.split(),20,3,'10')
    for p,g in strict.items():assert sig(g[0][0])==sig(g[1][0])
    print('strict pairs',sum(len(g[0]) for g in strict.values()))
    repeat=grid(634,'fonts wow drivers components 02-medium original'.split(),20,8,'10')
    for p,g in repeat.items():assert sig(g[1][0])==sig(pace[p][1][0])
