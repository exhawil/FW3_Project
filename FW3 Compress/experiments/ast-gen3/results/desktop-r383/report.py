from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
old=lab.parent/'desktop-r329'
previous=(old/'report.py').read_text()
exec(previous[previous.index('def read('):previous.index("if __name__")].replace('491,490,492','519,520,522'))
exec(previous[previous.index('    def total('):previous.index('    for w in forward:',previous.index('    def total('))].replace('    def total','def total'))
def survey(p):
    rows=read(lab/f'D526/{p}-20.csv')
    for d in (519,520,522):
        path=old/f'D{d}/{p}-20.csv'
        if path.exists():
            ref=next(r for r in read(path) if r['arm']=='1')
            assert all(r['source']==ref['source'] and r['raw']==ref['raw'] for r in rows)
            assert len(rows)==int(ref['jobs'])
            assert sum(int(r['existing']) for r in rows)==int(ref['saved'])
            break
    else:raise AssertionError(p)
    def add(k):return sum(int(r[k]) for r in rows)
    print(p,len(rows),*[add(k) for k in 'existing spans bytes b256 b1024 b4096 b16384 b65536 top16 reuse'.split()])
if __name__=='__main__':
    exec((lab/'recover.py').read_text())
    for panel in 'inf wide mof original libraries managed programs drivers 01-easy 02-medium 03-hard 04-random'.split():survey(panel)
    samples='inf wide mof original libraries'.split()
    invalid={p:test(527,p,20,7,'0123456') for p in samples} # discard arms 4-6
    wide=samples+['01-easy','02-medium','03-hard']
    screen={p:test(528,p,20,4,'0645') for p in wide}
    cross='03-hard 02-medium 01-easy original libraries'.split()
    first={p:test(529,p,20,4,'012356') for p in cross}
    for p,g in first.items():print(p,[(r[0]['links'],r[0]['saved']) for r in g.values()])
    for p in ['02-medium','03-hard','01-easy','original','libraries','04-random']:
        rows=[{k:int(v) for k,v in x.items()} for x in trace(lab/f'D530/{p}-20.csv')]
        groups={a:[r for r in rows if r['arm']==a] for a in (0,1,3)}
        def extra(g):return sum(r['bytes'] for r in g)
        for a in groups:
            if p in first:assert extra(groups[0])-extra(groups[a])==first[p][0][0]['bytes']-first[p][a][0]['bytes']
        for a in [1,3]:
            hits=sorted([(r['bytes']-s['bytes'],s['group'],s['job'],s['weight'],s['ascii'],s['structured'],s['spread'],s['copied'],s['maxlen'],s['first'],s['last']) for r,s in zip(groups[0],groups[a]) if s['kind']>=15],reverse=True)
            print(p,a,len(hits),sum(r[0] for r in hits))
            for x in hits[:9 if p=='02-medium' or p=='03-hard' else 2]:print(*x)

    carry=test(531,'02-medium',20,7,'0123456')
    print('savings',[(r[0]['links'],r[0]['saved']) for r in carry.values()])
    paired='02-medium managed programs drivers wow late'.split()
    blend={p:test(532,p,20,7,'0654321') for p in paired}
    for a in (1,2):assert sig(blend['02-medium'][a][0])==sig(carry[a+2][0])
    for p,g in blend.items():print(p,[(a,g[0][0]['bytes']-r[0]['bytes'],r[0]['saved']-g[0][0]['saved']) for a,r in g.items()])
    order=test(533,'02-medium',20,7,'0123456')
    assert all(sig(order[a][0])==sig(carry[4][0]) for a in range(1,7))
    probe=test(534,'02-medium',20,7,'0654321')
    assert sig(probe[1][0])==sig(carry[4][0])
    variants='02-medium history rotated inverted split'.split()
    trial={w:{p:test(535,p,w,6,'01') for p in variants} for w in (20,8)}
    assert sig(trial[20]['02-medium'][1][0])==sig(probe[2][0])
    single={p:test(536,p,1,2,'10') for p in variants[:2]}
    for g in single.values():assert sig(g[0][0])==sig(g[1][0])
    controls='01-easy 03-hard 04-random original libraries managed programs drivers wow late inf wide mof eng kor unseen images holdout fonts ttc admx nls'.split()
    control={p:test(537,p,20,4,'10') for p in controls}
    total(list(control.values()),1)
    print([p for p,g in control.items() if sig(g[0][0])!=sig(g[1][0])])
    reduce={p:test(538,p,20,7,'0123456') for p in ('02-medium','inverted')}
    for p,g in reduce.items():assert sig(g[1][0])==sig(trial[20][p][1][0])
    assert read(lab/'D539/check.csv')==[{'valid':'32','rejected':'292'}]
    for w in [1,20]:
        for p in variants[:2]:
            g=test(540,p,w,2,'01')
            ref=(single if w==1 else trial[20])[p]
            assert all(sig(g[a][0])==sig(ref[a][0]) for a in (0,1))
    for p in ['02-medium','history','original']:
        v=[]
        for a in (0,1):
            rows=read(lab/f'D541/{p}-{a}.csv')
            assert len(rows)==3
            ref=(control if p=='original' else trial[20])[p][a][0]
            assert all(sig(r)==sig(ref) and int(r['arm'])==a and int(r['trial'])==i-1 for i,r in enumerate(rows))
            v.append(max(int(r['peak']) for r in rows))
        print(p,v,(v[1]-v[0])/1048576)
    last={p:test(542,p,20,12,'10') for p in variants[:2]}
    for p,u in last.items():
        both={a:trial[20][p][a]+u[a] for a in (0,1)}
        assert all(sig(both[a][0])==sig(u[a][0]) for a in (0,1))
        print(p,'paired',both[1][0]['bytes'])
        total([both],1)
        for k in ('pack','restore'):
            tm=[st.median(r[k] for r in both[a]) for a in (0,1)]
            print(k,tm,st.median(100*(1-y[k]/x[k]) for x,y in zip(both[0],both[1])))
    assert all(sig(g[0][0])==sig(g[1][0]) for g in control.values())
    for p in variants:
        assert all(sig(trial[20][p][a][0])==sig(trial[8][p][a][0]) for a in (0,1))
    for ids in [[535,536,537,540,541,542],[527,528,529,531,532,533,534,535,536,537,538,540,541,542]]:
        rows=[r for d in ids for path in (lab/f'D{d}').glob('*.csv') for r in read(path)]
        print('round trips',len(rows),sum(r['arm']=='1' for r in rows))
    print('23 inputs, means over all pairs per input, then sums')
    medium={a:trial[20]['02-medium'][a]+last['02-medium'][a] for a in (0,1)}
    inputs=list(control.values())+[medium]
    for k in ('bytes','pack','restore'):
        x,y=[sum(st.mean(r[k] for r in g[a]) for g in inputs) for a in (0,1)]
        print(k,x,y,100*(1-y/x))
