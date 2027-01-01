from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
old=lab.parent/'desktop-r417'
source=(lab.parent/'desktop-r329/report.py').read_text()
exec(source[source.index('def read('):source.index("if __name__")].replace('491,490,492','552,554,555,556'))
exec(source[source.index('    def total('):source.index('    for w in forward:',source.index('    def total('))].replace('    def total','def total'))
def check(*args):
    g=test(*args)
    for v in g.values():assert sig(v[0])==sig(g[0][0])
    return g
def show(gs):
    for p,g in gs.items():
        print(p,[(a,round(100*(1-sum(r['pack'] for r in v)/sum(r['pack'] for r in g[0])),2),sum(r['pack']<s['pack'] for r,s in zip(v,g[0]))) for a,v in g.items() if a])
if __name__=='__main__':
    first='inverted 02-medium original libraries'.split()
    floor={p:check(562,p,20,4,'01234567') for p in first}
    show(floor)
    three='original programs fonts images holdout'.split()
    tri={p:check(563,p,20,5,'01234567') for p in three}
    show(tri)
    five=first+['03-hard']
    early={p:check(564,p,20,4,'07431562') for p in five}
    show(early)
    signal={p:check(566,p,20,4,'07654321') for p in three+first[:2]}
    show(signal)
    large=first[:2]+['rotated','wow','managed']
    risk={p:check(567,p,20,4,'01234567') for p in large}
    show(risk)
    smooth={p:check(568,p,20,7,'0123456') for p in three}
    show(smooth)
    for a in range(1,7):total(list(smooth.values()),a)
    hybrid={p:check(569,p,20,6,'012345') for p in ['holdout','images','raster']}
    show(hybrid)
    print('depth', [g[0][0]['depth'] for g in hybrid.values()])
    side={p:check(570,p,20,7,'0123456') for p in ['inverted','history','02-medium']}
    show(side)
    extra='raster components legacy32 locale'.split()
    pool=three+extra
    compact={p:check(571,p,20,8,'01') for p in pool}
    show(compact)
    print([(p,g[0][0]['raw'],g[0][0]['depth']) for p,g in compact.items()])
    total(list(compact.values()),1)
    lead={p:check(572,p,20,7,'0654321') for p in ['inverted','shift','zigzag']}
    show(lead)
    print({p:(g[0][0]['links'],g[0][0]['saved']) for p,g in lead.items()})
    bias={p:check(573,p,20,12,'03214') for p in hybrid}
    show(bias)
    active=pool[:-1]
    def stats(gs):
        for p,g in gs.items():
            print(p,*(round(st.mean(r['pack'] for r in g[a]),3) for a in (0,1)),*(round(st.mean(r['restore'] for r in g[a]),3) for a in (0,1)))
        show(gs)
        total(list(gs.values()),1)
    reverse={w:{p:check(574,p,w,8,'10') for p in active} for w in [20,8]}
    both={p:{a:compact[p][a]+reverse[20][p][a] for a in (0,1)} for p in active}
    for p in active:
        assert all(sig(r)==sig(compact[p][0][0]) for a in (0,1) for r in both[p][a])
    stats(both)
    stats(reverse[8])
    assert read(lab/'D575/check.csv')==[dict(checks='2264',short='1016',repeated='1484')]
    for p in three+['raster']:
        peaks=[]
        for a in (0,1):
            v=read(lab/f'D576/{p}-{a}.csv')
            assert len(v)==3 and all(sig(r)==sig(compact[p][0][0]) and int(r['arm'])==a and int(r['trial'])==i-1 for i,r in enumerate(v))
            peaks.append(max(int(r['peak']) for r in v))
        print(p,peaks,(peaks[1]-peaks[0])/1048576)
    controls='01-easy 02-medium 03-hard 04-random inverted libraries managed drivers wow late inf wide mof eng kor unseen ttc admx nls'.split()
    regular={p:check(577,p,20,4,'10') for p in controls}
    assert all(g[0][0]['depth']!=3 for g in regular.values())
    assert all(g[0][0]['depth']==3 for g in both.values())
    full={p:g for p,g in regular.items() if p!='inverted'}|{p:both[p] for p in three}
    assert len(full)==23
    for title,sets in [('all',full),('off',{p:regular[p] for p in regular if p!='inverted'}),('on',{p:both[p] for p in three}),('new',{p:both[p] for p in ['components','legacy32']})]:
        for k in ['bytes','pack','restore']:
            x,y=[sum(st.mean(r[k] for r in g[a]) for g in sets.values()) for a in (0,1)]
            print(title,k,x,y,100*(1-y/x))
    single={p:check(578,p,1,2,'01') for p in ['original','holdout']}
    assert all(g[0][0]['depth']==0 for g in single.values())
    for p in three:
        v=[{k:int(x) for k,x in row.items()} for row in read(lab/f'D579/{p}-20.csv')]
        def stat(a,i):
            g=[r for r in v if r['arm']==a and r['trial']==i]
            assert len(g)==compact[p][0][0]['jobs'] and sorted(r['ordinal'] for r in g)==list(range(len(g)))
            assert len({r['window'] for r in g})==1
            w=g[0]['dispatch']
            freq=g[0]['freq']/1000
            tail=sum(w-max([r['end'] for r in g if r['worker']==t] or [0]) for t in range(20))/20
            return [w/freq,tail/freq,max(g,key=lambda r:r['end'])['idx']]
        print('trace',p)
        for a in [0,1]:
            results=[stat(a,i) for i in range(6)]
            print(*[round(st.mean(v),3) for v in list(zip(*results))[:2]], [v[2] for v in results])
    for ids in [[571,574,576,577,578],[562,563,564,*range(566,575),576,577,578]]:
        rows=[r for d in ids for f in (lab/f'D{d}').glob('*.csv') for r in read(f)]
        print('round trips',len(rows))
