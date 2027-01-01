from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
old=lab.parent/'desktop-r558'
source=(lab.parent/'desktop-r329/report.py').read_text()
exec(source[source.index('def read('):source.index("if __name__")].replace('491,490,492','604,606,607,608'))
exec(source[source.index('    def total('):source.index('    for w in forward:',source.index('    def total('))].replace('    def total','def total'))
def group(d,pool,w,n,arms):
    g={p:test(d,p,w,n,arms) for p in pool}
    for p,h in g.items():
        assert all(sig(h[0][0])==sig(v[0]) for v in h.values())
        print(p,*[round(st.median(x["restore"] for x in v),3) for v in h.values()])
    sums(g)
    return g
def sums(g):
    for a in next(iter(g.values())):
        x=sum(st.mean(i['restore'] for i in h[0]) for h in g.values())
        y=sum(st.mean(i['restore'] for i in h[a]) for h in g.values())
        print('total',a,round(x,3),round(y,3),round(100*(1-y/x),2),sum(j['restore']<i['restore'] for h in g.values() for i,j in zip(h[0],h[a])))

def trace(p,d=660):
    rows=read(lab/f'D{d}/{p}-20.csv')
    ref=read(lab.parent/f'desktop-r664/D651/{p}-20.csv')[0]
    series=[]
    for t in range(5):
        g=[{k:int(v) for k,v in r.items()} for r in rows if int(r['trial'])==t]
        assert [r['i'] for r in g]==list(range(int(ref['jobs'])))
        assert sum(bool(r['start']) for r in g)==int(ref['links'])
        assert all(r['start']>=r['decoded'] and r['check']>=r['start']+r['copy'] for r in g if r['start'])
        end=[r['exit'] for r in g[:20]]
        copies=[sum(r['copy'] for r in g if r['copier']==i) for i in range(20)]
        wall=g[0]['stop']
        assert 0<min(end)<=max(end)<=wall
        cutoff=min(end)
        late=sum(max(0,r['start']+r['copy']-max(cutoff,r['start'])) for r in g)
        series.append([wall,sum(copies),max(copies),copies[end.index(max(end))],cutoff,max(end)-cutoff,wall-st.mean(end),late])
    print(p,*[round(st.mean(x)/1e6,4) for x in zip(*series)])
if __name__=='__main__':
    panels='02-medium repository libraries managed fonts original'.split()
    for p in panels:trace(p)
    leaf=group(661,panels,20,5,'0123456')
    early=group(662,panels,20,5,'0123567')
    tail=group(663,panels,20,5,'0123456')
    rank=group(664,panels,20,6,'0123456')
    def corr(x,y):
        return round(st.correlation(x,y),3) if st.pvariance(x) else 0
    for p in panels:
        data=[{k:int(v) for k,v in r.items()} for r in read(lab/f'D660/{p}-20.csv')]
        for a in (1,4):
            jobs=[{k:int(v) for k,v in r.items()} for r in read(lab/f'D665/{p}-20.csv') if int(r['opt'])==a]
            jobs.sort(key=lambda r:r['i'])
            assert [j['i'] for j in jobs]==list(range(len(data)//5))
            actual=[st.median(r['decoded']-r['begin'] for r in data if r['i']==j['i']) for j in jobs]
            print(p,a,len(jobs),sum(bool(r['seq']) for r in jobs),*[corr([r[k] for r in jobs],actual) for k in ('z','seq','cost')])
    command=group(667,panels,20,6,'0123456')
    def corr(x,y):
        return round(st.correlation(x,y),3) if st.pvariance(x) else 0
    for p in panels:
        data=[{k:int(v) for k,v in r.items()} for r in read(lab/f'D660/{p}-20.csv')]
        for a in (1,4):
            jobs=[{k:int(v) for k,v in r.items()} for r in read(lab/f'D668/{p}-20.csv') if int(r['opt'])==a]
            jobs.sort(key=lambda r:r['i'])
            assert [j['i'] for j in jobs]==list(range(len(data)//5))
            actual=[st.median(r['decoded']-r['begin'] for r in data if r['i']==j['i']) for j in jobs]
            print(p,a,len(jobs),sum(bool(r['seq']) for r in jobs),*[corr([r[k] for r in jobs],actual) for k in ('z','seq','cost')])
    train='02-medium repository libraries managed'.split()
    light=group(669,train,20,7,'0123456')
    def metrics(pairs):
        for p,h in pairs.items():
            x,y=[st.median(j['restore'] for j in v) for v in h.values()]
            print(p,round(x,3),round(y,3),round(100*(1-y/x),2),sum(i['restore']>j['restore'] for i,j in zip(h[0],h[1])))
        print('raw,encoded',*[sum(h[0][0][k] for h in pairs.values()) for k in ['raw','bytes']])
        sums(pairs)
    everything=group(670,'original 01-easy 02-medium 03-hard 04-random libraries fonts managed admx components drivers eng holdout images inf jumbo kor late legacy32 locale middle mof nls programs raster repository ttc unseen wide wow'.split(),20,8,'10')
    for p,h in everything.items():
        ref=read(lab.parent/f'desktop-r664/D651/{p}-20.csv')[0]
        assert sig(h[0][0])==sig(ref)
    metrics(everything)
    def validate(g):
        for p,h in g.items():
            assert all(r['ranks']=='0' for r in h[0])
            assert len(set(r['ranks'] for r in h[1]))==1
        print('ranked',*[p for p,h in g.items() if int(h[1][0]['ranks'])])
    validate(everything)
    for active in [True,False]:
        sub={p:g for p,g in everything.items() if bool(int(g[1][0]['ranks']))==active}
        print('eligible',active,len(sub))
        sums(sub)
    sums({p:h for p,h in everything.items() if p not in panels})
    for p in train:
        r,=read(lab/f'D671/{p}-20.csv')
        assert [int(r[k]) for k in ('threads','passed','rejected','rankedFailures')]==[20,9,8,8]
        assert all(r[k]==everything[p][0][0][k] for k in ('source','wire'))
    print('damage',9*len(train),8*len(train))
    for w in (8,2):
        small=group(672,'02-medium repository libraries managed legacy32 jumbo'.split(),w,6,'01')
        metrics(small)
        validate(small)
    newsets=group(673,'winexe sysapps wowexe'.split(),20,10,'01')
    metrics(newsets)
    validate(newsets)
    assert read(lab/'D674/guard.csv')==[dict(passed='32',rejected='144')]
    assert read(lab/'D674/chain.csv')==[dict(raw='675282944',wire='167790092',passed='8',rejected='32')]
    print('guard ok')
    for w in (20,1):
        solo={}
        for p in '02-medium repository libraries managed legacy32 jumbo'.split():
            h={}
            for a in [0,1]:
                rows=read(lab/f'D675/{p}-{w}-{a}.csv')
                assert len(rows)==5
                for i,r in enumerate(rows):
                    assert (int(r['trial']),int(r['arm']),int(r['threads']))==(i-1,a,w)
                    assert sig(r)==sig(rows[0]) and int(r['peak'])>0
                    for k in ('restore','pack','peak'):r[k]=float(r[k])
                h[a]=rows[1:]
            assert sig(h[0][0])==sig(h[1][0])
            if w==20:assert sig(h[0][0])==sig(everything[p][0][0])
            solo[p]=h
            print(w,p,*[round(st.median(r['restore'] for r in v),3) for v in h.values()],*[round(v[-1]['peak']/1048576,2) for v in h.values()])
        sums(solo)
    for p in panels:
        trace(p)
        trace(p,676)
    cross=group(677,'framework packages native resources clr32'.split(),20,10,'01')
    metrics(cross)
    validate(cross)
    sums({**cross,**newsets})
    sums({**everything,**cross,**newsets})
    repeat=group(678,'sysapps winexe wowexe'.split(),20,16,'10')
    metrics(repeat)
    validate(repeat)
    for p in repeat:assert sig(repeat[p][0][0])==sig(newsets[p][0][0])
    combined={**everything,**cross,**newsets}
    assert len(combined)==38
    print('all',*[sum(h[0][0][k] for h in combined.values()) for k in ('raw','bytes')])
    for active in (True,False):sums({p:h for p,h in combined.items() if bool(int(h[1][0]['ranks']))==active})
    counts=[sum(len(read(f)) for f in (lab/f'D{d}').glob('*.csv')) for d in (661,662,663,664,667,669,670,672,673,675,677,678)]
    print('rows',counts,sum(counts))
    assert counts==[252,252,252,294,294,224,540,168,66,120,110,102]
    assert all(int(r['seq'])==900000008 for r in read(lab/'D666/02-medium-20.csv'))
