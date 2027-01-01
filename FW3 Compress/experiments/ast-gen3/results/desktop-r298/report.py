from pathlib import Path
lab=Path(__file__).resolve().parent
prior=(lab.parent/'desktop-r278/report.py').read_text()
exec(prior[:prior.index("if __name__==")])
# The schedule trials change frame and link counts. Verify them per arm.
original=original.replace("r['raw'],r['source'],r['jobs'],r['links'],r['saved'],r['depth']","r['raw'],r['source'],r['depth']").replace("r['bytes'],r['wire']","r['bytes'],r['wire'],r['jobs'],r['links'],r['saved']")
exec(original[original.index('def engine('):original.index("if __name__")])
def cross(i,panels,n,order):
    runs={}
    for panel in panels.split():
        a=test(i,panel,20,n,order)
        b=test(i,panel,1,n,order)
        assert all(signature(a[k][0])==signature(b[k][0]) for k in a)
        runs[panel]=a
    return runs
if __name__=='__main__':
    screen=cross(481,'inf mof',5,'01234')

    split=cross(482,'wide eng',5,'04321')
    slabs=cross(483,'wide inf mof eng',5,'01234')
    for p in slabs:assert signature(slabs[p][0][0])==signature({**screen,**split}[p][0][0])
    queues={p:test(484,p,20,7,'0123456') for p in ('wide','inf','mof')}
    for p in queues:assert signature(queues[p][1][0])==signature(slabs[p][3][0])
    balanced={p:test(485,p,20,7,'0654321') for p in ('mof','inf','wide')}
    fast={p:test(486,p,20,7,'0123456') for p in ('eng','mof','wide','inf')}
    from collections import Counter
    import csv
    for p in ('inf','wide','mof'):
        r=test(487,p,20,6,'021')
        with (lab/f'D487/{p}-times.csv').open(newline='') as f:samples=[list(map(int,row)) for row in csv.reader(f)]
        for arm in r:
            for side in (1,0):
                last=[];times=[];total=[];start=[]
                for i in range(6):
                    jobs=[x for x in samples if x[:3]==[i,arm,side]]
                    assert len(jobs)==r[arm][i]['jobs'] and len(jobs)==len(set(x[3] for x in jobs))
                    slow=max(jobs,key=lambda x:x[-1])
                    last.append(tuple(slow[j] for j in (3,5,6,7)))
                    times.append((slow[-1]-slow[-2])/1e6)
                    start.append(slow[-2]/1e6)
                    total.append(sum(x[-1]-x[-2] for x in jobs)/1e6)
                print('tail',p,arm,side,*[round(st.median(v),3) for v in [start,times,total]],Counter(last).most_common(2))
    ordered={p:test(488,p,20,12,'012345') for p in ('inf','wide')}
    for p in ordered:assert all(signature(v[0])==signature(fast[p][2][0]) for v in ordered[p].values())
    panels='kor eng mof wide inf'.split()
    selected={}
    for w in (20,8,1):
        selected[w]={p:test(489,p,w,10,'10') for p in panels}
        for p in panels:
            if p in slabs:assert signature(slabs[p][0][0])==signature(selected[w][p][0][0])
        combined([selected[w][p] for p in panels if p!='wide'])
    covers='02-medium 01-easy 03-hard 04-random managed programs libraries drivers wow late ttc fonts admx nls'.split()
    general={p:test(490,p,20,6,'01') for p in covers}
    for p,g in general.items():print('diff',p,g[0][0]['bytes']-g[1][0]['bytes'])
    combined(list(general.values()))
    for g in general.values():assert signature(g[0][0])==signature(g[1][0])
    ver={}
    for w in (20,8,1):
        ver[w]={p:test(491,p,w,12,'01') for p in panels+['unseen']}
        for p in panels:
            for a in [0,1]:assert signature(ver[w][p][a][0])==signature(selected[w][p][a][0])
        combined([ver[w][p] for p in ['inf','mof','eng','kor','unseen']])
    stress={p:test(492,p,20,4,'01') for p in 'images holdout random32 walk sparse gray sprite audio index longwords'.split()}
    for p,g in stress.items():
        if p=='longwords':continue
        ref=next(x for x in read(lab.parent/'desktop-r278/D476'/f'{p}-20.csv') if int(x['arm'])==1)
        assert tuple(map(str,signature(g[0][0])))==signature(ref)
        assert signature(g[0][0])==signature(g[1][0])
    assert [int(x) for x in read(lab/'D493/check.csv')[0].values()]==[72,24,24,24,936]
    for p in ['inf','mof','wide','unseen','longwords','02-medium']:
        peaks=[]
        g={**general,**ver[20],**stress}[p]
        for a in (0,1):
            rows=read(lab/f'D494/{p}-{a}.csv')
            assert [int(x['trial']) for x in rows]==[-1,0,1]
            assert all(int(x['threads'])==20 and int(x['arm'])==a and tuple(map(str,signature(g[a][0])))==signature(x) for x in rows)
            peaks.append(max(int(x['peak']) for x in rows)/(1<<20))
        print(p,'peak MiB',*[round(v,2) for v in peaks],round(peaks[1]-peaks[0],2))
    for w in (20,8,1):
        groups=[ver[w][p] for p in ['inf','mof','eng','kor','unseen']]
        print(w,*[sum(g[a][0][k] for g in groups) for k in ('raw','bytes') for a in (0,1)])
        combined(groups)

    for w in (1,20):
        for p in ['policy16','inf','longwords','xml']:
            g=test(496 if p=='xml' else 495,p,w,3,'01')
            if p=='inf' or (p=='longwords' and w==20):
                for a in (0,1):assert signature(g[a][0])==signature(({**ver[w],**stress})[p][a][0])
            if p in ('policy16','xml'):assert signature(g[0][0])==signature(g[1][0])
    for w in (20,8,1):
        real=['inf','eng','mof','kor']
        merged={p:{a:selected[w][p][a]+ver[w][p][a] for a in (0,1)} for p in real}
        print('D489+491 same inputs',w,*[sum(g[a][0][k] for g in merged.values()) for k in ('raw','bytes') for a in (0,1)])
        combined(list(merged.values()))
        for p,g in merged.items():
            print(p,*(g[a][0]['bytes'] for a in (0,1)),*[round(100*(1-sum(r[k] for r in g[1])/sum(r[k] for r in g[0])),2) for k in ('pack','restore')])
    print('Resident round trips',sum(len(read(p)) for p in lab.glob('D*/*.csv') if p.name!='check.csv' and '-times' not in p.name))
