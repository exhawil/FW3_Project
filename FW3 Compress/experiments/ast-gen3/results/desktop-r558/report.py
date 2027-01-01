from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
old=lab.parent/'desktop-r525'
source=(lab.parent/'desktop-r329/report.py').read_text()
exec(source[source.index('def read('):source.index("if __name__")].replace('491,490,492','588,590,591'))
exec(source[source.index('    def total('):source.index('    for w in forward:',source.index('    def total('))].replace('    def total','def total'))
def sizes(groups):
    for p,g in groups.items():
        print(p,g[0][0]['bytes'],*[g[0][0]['bytes']-v[0]['bytes'] for v in list(g.values())[1:]])
if __name__=='__main__':
    panels='libraries managed programs fonts inf original 02-medium'.split()
    sweep={p:test(595,p,20,1,'012345678') for p in panels}
    sizes(sweep)
    quicker={p:test(596,p,20,1,'0123456789') for p in panels}
    sizes(quicker)
    for a in range(1,10):total(list(quicker.values()),a)
    bins='managed libraries fonts original 02-medium'.split()
    owned={p:test(597,p,20,2,'0123456789') for p in bins}
    sizes(owned)
    for a in range(1,10):total(list(owned.values()),a)
    more='ttc nls drivers components locale legacy32 wow late 01-easy 03-hard'.split()
    general={p:test(598,p,20,1,'0246789') for p in more}
    sizes(general)
    trace='libraries managed programs fonts original 02-medium wow late components drivers'.split()
    for p in trace:
        rows=read(lab/f'D599/{p}-20.csv')
        g={**quicker,**general}[p][0]
        assert len(rows)==g[0]['jobs']
        def agg(rs):
            cnt=[sum(int(r[k]) for r in rs) for k in ['d1','d2','d3','d4','d8']]
            total=max(1,sum(cnt))
            return [*cnt,*[round(sum(int(r[k]) for r in rs)/(total*n),3) for k,n in zip(['triples','nonzero','ordered'],[682,2048,2048])]]
        print(p,*agg(rows),'dense',*agg([r for r in rows if int(r['raw'])<=8192*16*sum(int(r[k]) for k in ['d1','d2','d3','d4','d8'])]))
    native='managed libraries components original 02-medium wow'.split()
    first={p:test(600,p,20,1,'012345678') for p in native}
    sizes(first)
    for a in range(1,9):total(list(first.values()),a)
    fused={p:test(601,p,20,2,'0123456') for p in native}
    sizes(fused)
    for a in range(1,7):total(list(fused.values()),a)
    assert read(lab/'D602/check.csv')==[dict(cases='3672',transformed='1053')]
    vector={p:test(603,p,20,2,'0654321') for p in native}
    sizes(vector)
    for a in range(1,7):total(list(vector.values()),a)
    result={p:test(604,p,20,8,'01') for p in native}
    for p,g in result.items():
        assert sig(g[1][0])==sig(vector[p][1][0]) and sig(g[0][0])==sig(vector[p][0][0])
    total(list(result.values()),1)
    assert list(map(int,read(lab/'D605/check.csv')[0].values()))==[3456,1584,64,128,86,43,774]
    side='01-easy 03-hard 04-random programs drivers fonts ttc nls late legacy32 locale inf wide mof eng kor unseen admx images middle holdout raster'.split()
    controls={p:test(606,p,20,4,'10') for p in side}
    sizes(controls)
    total(list(controls.values()),1)
    def aggregate(g):
        vals=[sum(v[a][0]['bytes'] for v in g.values()) for a in [0,1]]
        for key in ['pack','restore']:
            val=[sum(st.mean(r[key] for r in v[a]) for v in g.values()) for a in [0,1]]
            vals.extend([round(x,4) for x in val]+[round(100*(1-val[1]/val[0]),3)])
        print(len(g),*vals)
    all20={**result,**controls}
    aggregate(all20)
    aggregate({p:all20[p] for p in ['01-easy','02-medium','03-hard','04-random']})
    unseen={p:test(607,p,20,8,'10') for p in ['jumbo','repository']}
    aggregate(unseen)
    aggregate({**all20,**unseen})
    aggregate({p:g for p,g in {**all20,**unseen}.items() if g[0][0]['bytes']!=g[1][0]['bytes']})
    single={p:test(608,p,1,4,'01') for p in 'libraries managed 02-medium original jumbo repository'.split()}
    sizes(single)
    aggregate(single)
    full={**all20,**unseen}
    assert all(g[1][0]['bytes']<=g[0][0]['bytes'] for g in full.values())
    for p,g in full.items():
        if g[0][0]['bytes']==g[1][0]['bytes']:assert sig(g[0][0])==sig(g[1][0])
    for p in ('managed','libraries','components','02-medium','original','jumbo','repository'):
        vals=[]
        for a in (0,1):
            r=read(lab/f'D609/{p}-{a}.csv')
            assert len(r)==3 and all(sig(y)==sig(full[p][a][0]) and int(y['trial'])==i-1 and int(y['arm'])==a and y['threads']=='20' for i,y in enumerate(r))
            vals.append(max(int(y['peak']) for y in r))
        print('peak MiB',p,*[round(v/1048576,2) for v in vals])
    for p in ('libraries','managed','02-medium'):
        for w in (1,20):
            g=test(610,p,w,1,'10')
            baseline=(single if w==1 else full)[p]
            for a in (0,1):assert sig(g[a][0])==sig(baseline[a][0])
    print('cross ok')
    repeat={p:test(611,p,20,6,'10') for p in 'repository jumbo late programs drivers legacy32 wow 02-medium original components libraries managed'.split()}
    for p,g in repeat.items():
        for a in (0,1):assert sig(g[a][0])==sig(full[p][a][0])
    aggregate(repeat)
    combined={p:{a:g[a]+repeat[p][a] for a in [0,1]} for p,g in full.items() if p in repeat}
    aggregate(combined)
    aggregate({**full,**combined})
    for p,g in combined.items():
        x,y=[g[a][0]['bytes'] for a in (0,1)]
        print(p,x,y,round(100*(1-y/x),3),*[round(st.median(r[k] for r in g[a]),3) for k in ('pack','restore') for a in (0,1)])
    for firstRun in (595,604):
        print('comparisons',firstRun,sum(len(read(path)) for i in range(firstRun,612) if i not in (599,602,605) for path in (lab/f'D{i}').glob('*.csv')))
    print('all audits passed')
