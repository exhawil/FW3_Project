from pathlib import Path
from statistics import median,mean
import csv,sys
from collections import defaultdict
path=Path(sys.argv[1])
def rows(p):
    with p.open() as f:
        for x in csv.DictReader(f):
            yield {k:(v if k in ('layout','op','set','role','group') else float(v) if '.' in v else int(v)) for k,v in x.items()}
cpus=list(rows(path.parent/'cpus1213.csv'))
top={r['cpu']:r for r in cpus}
assert len(top)==len(cpus)==20
for role,count in zip("pes",(6,8,6)):assert sum(r['role']==role for r in cpus)==count
order=[r['cpu'] for r in cpus]
assert all(top[order[j]]['core']==top[order[14+j]]['core'] for j in range(6))
ref={(r['set'],r['frame']):r for r in rows(path.parent/'1211'/'w1.csv') if r['method']==0 and r['trial']==-1 and r['op']=='e'}
g=defaultdict(list)
for r in rows(path):
    k=r['layout'],r['trial'],r['mode'],r['op']
    g[k].append(r)
    assert r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
    assert top[r['cpu']]['eff']==r['eff'] and top[r['cpu']]['core']==r['core']
    if r['layout'] in ('pair','medium','short','mixed'):
        old=ref['medium' if r['layout']=='pair' else r['layout'],r['frame']]
        assert (r['raw'],r['packed'],r['tag'])==(old['raw'],old['bytes'],old['tag'])
pair=path.stem=='1213'
layouts={'pair':48} if pair else {'mixed':51,'short':51,'medium':146}
ordered=path.stem=='1215'
if ordered:layouts={'short':51,'mixed':51,'medium':146}
trials,methods=(6,4) if pair else (6,6) if ordered else (5,5)
auto=path.stem in ('1216','1217','1218','1219')
if auto:
    trials,methods=6,3
    dev={(r['group'],r['frame']):r for r in rows(path.parent/'1212.csv') if r['trial']==-1}
    if path.stem!='1218':
        layouts=dict.fromkeys(['01-easy','02-medium','03-hard','04-random'],146)
        layouts['mixed']=51
    else:
        with (path.parent/'hold1218.csv').open() as f:
            total=sum(int(r['bytes']) for r in csv.DictReader(f))
        layouts={'dll':(total+4194303)//4194304}
balanced=path.stem=='1219'
if balanced:trials=12
def mode(j,t):
    if balanced and t>=0:
        cycle=['012','120','201','021','210','102']
        return int(cycle[min(t,11-t)][j])
    return (j+(t+1)*(2 if path.stem=='1214' else 1))%methods
assert list(g)==[(label,t,mode(j,t),op) for label in layouts
                  for t in range(-1,trials) for j in range(methods) for op in 'ed']
for (name,t,m,op),rs in g.items():
    assert [r['frame'] for r in rs]==list(range(layouts[name]))
    assert len({r['wall'] for r in rs})==1
    for r in rs:
        w=r['worker']
        assert r['codec']==(620 if pair and m>=2 else 573)
        if pair:
            assert w==r['frame']%6
            cpu=order[14+w-3] if w>=3 and m%2 else order[w]
        elif auto:
            i=r['frame']
            if name=='dll':assert r['raw']==min(4194304,total-i*4194304)
            elif name!='mixed':
                origin=dev[name,i]
                assert (r['raw'],r['packed'])==(origin['raw'],origin['packed'])
            base=g[name,-1,0,'e'][i]
            assert (r['raw'],r['packed'],r['tag'])==(base['raw'],base['packed'],base['tag'])
            assert 0<=w<20
            if m!=2 or op!='e' or name=='04-random' or (name=='01-easy' and path.stem!='1216'):continue
            assert w<14
            cpu=order[w]
        elif ordered:
            assert w<(14 if op=='e' and m in (2,4,5) else 20)
            if op!='e' or m not in (2,4):continue
            cpu=order[w]
        elif m:
            assert w<12+2*m
            cpu=order[w]
        else:continue
        assert cpu==r['cpu']==r['end_cpu']
print('verified',sum(map(len,g.values()))//2,'peak MiB',round(max(rs[0]['peak'] for rs in g.values())/2**20,1))
def summary(rs):
    ends=defaultdict(float)
    for r in rs:ends[r['worker']]=max(ends[r['worker']],r['stop'])
    return rs[0]['wall'],sum(r['cycles'] for r in rs)/1e6,max(ends.values())-mean(ends.values()),rs[0]['plan']
print('layout op mode ms Mcycles tail_ms plan_ms delta% wins')
for name in layouts:
    for op in 'ed':
        for m in range(methods):
            metrics=[summary(g[name,t,m,op]) for t in range(trials)]
            time=[x[0] for x in metrics]
            if not m:base=time
            print(name,op,m,*(round(median(s),3) for s in zip(*metrics)),
                  round(100*(median(time)/median(base)-1),2),sum(a<b for a,b in zip(time,base)))
if auto:
    main=[name for name in layouts if name!='mixed']
    print('packed',sum(r['packed'] for name in main for r in g[name,-1,0,'e']))
    for op in 'ed':
        def totals(m):
            return [sum(g[name,t,m,op][0]['wall'] for name in main) for t in range(trials)]
        a,b,c=map(totals,range(3))
        print(op,'median of sums ms',*(round(median(x),3) for x in (a,b,c)),
            'paired wins vs fifo / weighted',sum(i<j for i,j in zip(c,a)),sum(i<j for i,j in zip(c,b)))
    if balanced:
        for name in layouts:
            for m in (0,2):
                times=[median(g[name,t,m,'e'][0]['wall'] for t in range(trials) if mode(j,t)==m) for j in range(3)]
                print('position',name,m,*(round(v,3) for v in times))
if not pair:sys.exit()
audit={r['frame']:r for r in rows(path.parent/'1209'/'walk-audit.csv') if r['set']=='02-medium' and r['probes']}
for label in (151,243):
    work=[audit[i] for i in range(48) if i%6<3 and g['pair',0,0,'e'][i]['tag']==label]
    def count(k):return sum(x[k] for x in work)
    lo=2*count('probes')
    hi=lo+2*(count('repeats')+count('left')+count('right'))
    print('573 anchor',label,'raw',count('raw'),'slot write bounds',lo,hi,'source checks',count('sourceChecks'))
for m in (0,2):
    for op in 'ed':
        for label in (151,243):
            cases=[]
            for i in range(48):
                if i%6>=3 or g['pair',0,m,op][i]['tag']!=label:continue
                z=audit[i]
                def costs(x):
                    rr=[g['pair',t,x,op][i] for t in range(trials)]
                    return median(r['cycles'] for r in rr),median(r['stop']-r['start'] for r in rr)
                c1,t1=costs(m)
                c2,t2=costs(m+1)
                unit=z['probes'] if op=='e' else g['pair',0,m,op][i]['raw']
                cases.append([c2/c1,t2/t1,c1/unit,c2/unit])
            print('anchor',m,op,label,len(cases),*(round(median(x),3) for x in zip(*cases)))
