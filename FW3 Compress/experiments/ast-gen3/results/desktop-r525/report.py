from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
old=lab.parent/'desktop-r461'
source=(lab.parent/'desktop-r329/report.py').read_text()
exec(source[source.index('def read('):source.index("if __name__")].replace('491,490,492','571,574,577,578'))
exec(source[source.index('    def total('):source.index('    for w in forward:',source.index('    def total('))].replace('    def total','def total'))
if __name__=='__main__':
    panels=['images','holdout','raster']
    for p in panels:
        rows=read(lab/f'D580/{p}-20.csv')
        for kind in sorted({r['kind'] for r in rows}):
            vals=[r for r in rows if r['kind']==kind]
            def tot(k):return sum(int(r[k]) for r in vals)
            print(p,kind,len(vals),*[tot(k) for k in ('raw','wire','eligible','map','active','dense')],*[round(tot(k)/max(1,tot('dense')),4) for k in ('one','two','four','eight')])
    first={p:test(581,p,20,5,'01234') for p in panels}
    probes=panels+['gray','sprite','sparse']
    second={p:test(582,p,20,7,'0123456') for p in probes}
    for a in range(1,7): total([second[p] for p in panels[:2]],a)
    density={p:test(583,p,20,1,'0123456789') for p in panels+['walk','audio','random32','index']}
    for p,g in density.items():print(p,*[g[0][0]['bytes']-a[0]['bytes'] for a in g.values()])
    generated='walk audio random32 index gray sprite sparse'.split()
    variants={p:test(584,p,20,2,'01234567') for p in panels+generated}
    for p,g in variants.items():print(p,*[g[0][0]['bytes']-a[0]['bytes'] for a in g.values()])
    sims='steps near slopes walk raster images'.split()
    tiny={p:test(585,p,20,6,'012') for p in sims}
    quart={p:test(586,p,20,6,'021') for p in sims[:-1]+['holdout']}
    triples={p:test(587,p,20,4,'023') for p in sims+['holdout']}
    photos=['images','middle','holdout']
    final={w:{p:test(588,p,w,8,'01') for p in photos+['raster']} for w in (20,1)}
    for w,g in final.items():
        total([g[p] for p in photos],1)
        for p in panels:
            if w==20:assert sig(g[p][1][0])==sig(triples[p][3][0])
    guard=read(lab/'D589/check.csv')
    assert len(guard)==1 and [int(t) for t in guard[0].values()]==[120,7,35,66,949,30,12,6,6]
    controls='01-easy 02-medium 03-hard 04-random original programs fonts libraries inf wide managed drivers'.split()
    side={p:test(590,p,20,4,'10') for p in controls}
    print('changes',[p for p,g in side.items() if sig(g[0][0])!=sig(g[1][0])])
    total(list(side.values()),1)
    total(list(side.values())[:4],1)
    assert all(sig(g[0][0])==sig(g[1][0]) for g in side.values())
    sims2={p:test(591,p,20,8,'10') for p in generated+['steps','near','slopes']}
    for p,g in sims2.items():assert g[1][0]['bytes']<=g[0][0]['bytes']
    main20={**side,**sims2,**final[20]}
    for p in photos+['raster','walk','near','02-medium']:
        vals=[]
        for a in (0,1):
            v=read(lab/f'D592/{p}-{a}.csv')
            assert len(v)==3 and all(sig(r)==sig(main20[p][a][0]) and int(r['trial'])==i-1 and int(r['arm'])==a and r['threads']=='20' for i,r in enumerate(v))
            vals.append(max(int(r['peak']) for r in v))
        print('peak MiB',p,*[round(v/1048576,2) for v in vals])
    for w in (1,20):
        for p in ('middle','walk','near','sprite'):
            g=test(593,p,w,1,'01')
            if w==20 or p=='middle':
                ref=main20[p] if w==20 else final[1][p]
                for a in (0,1):assert sig(g[a][0])==sig(ref[a][0])
    for p in photos+['raster']:
        for a in (0,1):assert sig(final[1][p][a][0])==sig(final[20][p][a][0])
    for p,g in final[20].items():
        print(p,*[g[a][0]['bytes'] for a in (0,1)],round(100*(1-g[1][0]['bytes']/g[0][0]['bytes']),3))
    for d in (581,588):
        print('timed harness including warmups',d,sum(len(read(file)) for i in range(d,594) if i!=589 for file in (lab/f'D{i}').glob('*.csv')))
    print('verified')
    edges=read(lab/'D594/check.csv')
    assert len(edges)==1 and list(map(int,edges[0].values()))==[288,24,12,864]
    print('edges verified')
