from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
old=lab.parent/'desktop-r383'
source=(lab.parent/'desktop-r329/report.py').read_text()
exec(source[source.index('def read('):source.index("if __name__")].replace('491,490,492','535,537,536'))
exec(source[source.index('    def total('):source.index('    for w in forward:',source.index('    def total('))].replace('    def total','def total'))
def check(*args):
    g=test(*args)
    for v in g.values():
        assert sig(v[0])==sig(g[0][0])
    return g
if __name__=='__main__':
    two=['02-medium','inverted']
    ranked=[check(544,p,20,4,'01234567') for p in two]
    pre=[check(545,p,20,4,'07654321') for p in two]
    four=two+['03-hard','01-easy']
    deep=[check(546,p,20,4,'0123456') for p in four]
    five=two+['history','03-hard','01-easy']
    bridge=[check(547,p,20,5,'01234') for p in five]
    def plans(g):
        print('plan,pack',[(a,round(st.mean(float(r['planning']) for r in v),2),round(st.mean(r['pack'] for r in v),2)) for a,v in g.items()])
    scout=[check(548,p,20,4,'01234567') for p in five[:3]]
    for g in scout:plans(g)
    six=five+['libraries']
    seed=[check(549,p,20,4,'012345') for p in six]
    for g in seed:plans(g)
    resolved=[check(550,p,20,4,'0321') for p in six]
    for g in resolved:plans(g)
    layouts=two+['rotated','history','split']
    mix=[check(551,p,20,5,'01432') for p in layouts]
    for g in mix:plans(g)
    for a in [1,2,3,4]:total(mix,a)
    core=layouts+['libraries','managed']
    selected={p:check(552,p,20,8,'01') for p in core}
    total(list(selected.values()),1)
    assert [list(map(int,r.values())) for r in read(lab/'D553/check.csv')]==[[54,981,1550,30,72,137,3]]
    others='01-easy 03-hard 04-random original programs drivers wow late inf wide mof eng kor unseen images holdout fonts ttc admx nls'.split()
    control={p:check(554,p,20,4,'10') for p in others}
    total(list(control.values()),1)
    print([(p,round(st.median(100*(1-y['pack']/x['pack']) for x,y in zip(g[0],g[1])),2),g[0][0]['depth']) for p,g in control.items()])
    few=two+['history','libraries','managed','01-easy','03-hard']
    small={p:check(555,p,8,4,'10') for p in few}
    total(list(small.values()),1)
    one={p:check(556,p,1,2,'01') for p in ['02-medium','original']}
    assert all(g[0][0]['depth']==0 for g in one.values())
    for p in ['02-medium','history','original','libraries','split']:
        peaks=[]
        for a in (1,2):
            r=read(lab/f'D557/{p}-{a}.csv')
            assert len(r)==3 and all(int(j['trial'])==i-1 and int(j['threads'])==20 and int(j['arm'])==a and sig(j)==sig((control|selected)[p][0][0]) for i,j in enumerate(r))
            peaks.append(max(int(j['peak']) for j in r))
        print(p,peaks,(peaks[1]-peaks[0])/1048576)
    reverse={p:check(558,p,20,8,'10') for p in core}
    both={p:{a:selected[p][a]+reverse[p][a] for a in [0,1]} for p in core}
    def summary(p,g):
        print(p,*(round(st.median(r['pack'] for r in g[a]),3) for a in (0,1)))
        total([g],1)
    for p,g in both.items():
        assert all(sig(row)==sig(g[0][0]) for a in g.values() for row in a)
        summary(p,g)
    total(list(both.values()),1)
    inputs={p:g for p,g in (control|both).items() if p not in layouts[1:]}
    assert len(inputs)==23
    for name,groups in [('all',list(inputs.values())),('window',[g for g in inputs.values() if g[0][0]['depth']]),('stock',[g for g in inputs.values() if not g[0][0]['depth']])]:
        for k in ('bytes','pack','restore'):
            x,y=[sum(st.mean(r[k] for r in g[a]) for g in groups) for a in (0,1)]
            print(name,len(groups),k,x,y,100*(1-y/x))
    total([inputs[p] for p in ['libraries','managed','02-medium']],1)
    for p in two:
        three=[test(i,p,20,6,order,base=1) for i,order in [(559,'012'),(560,'210')]]
        g={a:three[0][a]+three[1][a] for a in (0,1,2)}
        ref=next(r for r in read(old/f'D535/{p}-20.csv') if r['arm']=='0')
        assert all(sig(row)==sig(ref) for row in g[0])
        assert all(sig(row)==sig(both[p][0][0]) for a in (1,2) for row in g[a])
        print(p,[[round(st.median(r[k] for r in g[a]),3) for k in ['pack','restore']] for a in g])
        for a,b in ((0,1),(0,2),(1,2)):total([{0:g[a],1:g[b]}],1)
    for ids in [range(544,561),[552,554,555,556,558],[557,559,560]]:
        rows=[r for d in ids if d!=553 for f in (lab/f'D{d}').glob('*.csv') for r in read(f)]
        print('round trips',len(rows))
    for p in ['01-easy','02-medium','03-hard','04-random','original','libraries','managed']:
        g=inputs[p]
        print(p,g[0][0]['bytes'],*[round(st.mean(r['pack'] for r in g[a]),4) for a in (0,1)],*[round(st.mean(r['restore'] for r in g[a]),4) for a in (0,1)])
    for k in ('pack','restore'):
        x,y=[sum(st.mean(r[k] for r in inputs[p][a]) for p in ['01-easy','02-medium','03-hard','04-random']) for a in (0,1)]
        print('610 MB x 4',k,x,y,100*(1-y/x))
