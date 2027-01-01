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
def parts(p):
    rows=read(lab/f'D646/{p}-20.csv')
    control=read(lab.parent/f'desktop-r651/D640/{p}-20.csv')[0]
    report=[]
    for trial in range(5):
        g=[{k:int(v) for k,v in r.items()} for r in rows if int(r['trial'])==trial]
        assert len(g)==int(control['jobs']) and [j['idx'] for j in g]==list(range(len(g)))
        tail=max(g,key=lambda r:r['begin']+r['duration'])
        links=[j for j in g if j['tag'] in (7,8,15,16)]
        assert all(j['ready']>=j['begin']+j['decode'] and j['ready']+j['copy']+j['hash']<=j['elapsed'] for j in links)
        owned=[j for j in links if j['owner']==tail['idx']]
        row=[tail['elapsed'],tail['begin'],tail['decode'],tail['duration'],len(links)*1000000,len(owned)*1000000,sum(j['copy'] for j in owned),sum(j['hash'] for j in owned),sum(j['copy'] for j in links),sum(j['hash'] for j in links)]
        report.append(row)
    print(p,*[round(st.mean(x)/1e6,3) for x in zip(*report)])
if __name__=='__main__':
    panels='02-medium libraries managed repository original fonts'.split()
    for p in panels:parts(p)
    screen=group(647,panels,20,6,'01234')
    share=group(648,panels,20,5,'0123456')
    rank=group(649,panels,20,5,'0123456')
    bits=group(650,panels,20,5,'0123456')
    def metrics(pairs):
        for p,h in pairs.items():
            x,y=[st.median(j['restore'] for j in v) for v in h.values()]
            print(p,round(x,3),round(y,3),round(100*(1-y/x),2),sum(i['restore']>j['restore'] for i,j in zip(h[0],h[1])))
        print('raw,encoded',*[sum(h[0][0][k] for h in pairs.values()) for k in ['raw','bytes']])
        sums(pairs)
    everything=group(651,'original 01-easy 02-medium 03-hard 04-random libraries fonts managed admx components drivers eng holdout images inf jumbo kor late legacy32 locale middle mof nls programs raster repository ttc unseen wide wow'.split(),20,8,'01')
    for p,h in everything.items():
        ref=read(lab.parent/f'desktop-r651/D640/{p}-20.csv')[0]
        assert sig(h[0][0])==sig(ref)
    metrics(everything)
    for active in [True,False]:
        sub={p:g for p,g in everything.items() if bool(g[0][0]['raw']>80<<20 and g[0][0]['links'])==active}
        print('eligible',active,len(sub))
        sums(sub)
    sums({p:h for p,h in everything.items() if p not in panels})
    assert read(lab/'D652/check.csv')==[dict(passed='32',rejected='144')]
    assert read(lab/'D653/check.csv')==[dict(raw='675282944',wire='167790092',passed='8',rejected='32')]
    r,=read(lab/'D654/check.csv')
    assert (r['passed'],r['rejected'])==('24','18') and 0<int(r['caught'])<=18 and int(r['helped'])>int(r['caught'])
    print('stress',r)
    for w in (8,2):
        low=group(655,'02-medium repository libraries managed'.split(),w,5,'10')
        metrics(low)
    extra=group(656,'native resources clr32'.split(),20,8,'10')
    metrics(extra)
    for w in (20,1):
        solo={}
        for p in '02-medium repository libraries original managed fonts'.split():
            h={}
            for a in [0,1]:
                rows=read(lab/f'D657/{p}-{w}-{a}.csv')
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
        stats=[{k:int(v) for k,v in row.items()} for row in read(lab/f'D658/{p}-20.csv')]
        assert len(stats)==12 and [r['arm'] for r in stats]==list(map(int,'010110011001'))
        for r in stats:
            assert r['jobs']==everything[p][0][0]['jobs'] and r['links']==everything[p][0][0]['links']
            assert 0<=r['moved']<=r['lent']<=r['links']
            if not r['arm']:assert r['lent']==0 and r['maxChecks']==r['maxSplices']
        print('audit',p,*[st.median(r[k] for r in stats[2:] if r['arm']==a) for a in (0,1) for k in ('maxSplices','maxChecks','lent','moved')])
    again=group(659,'repository 02-medium fonts original libraries'.split(),20,12,'10')
    for p,g in again.items():assert sig(g[0][0])==sig(everything[p][0][0])
    metrics(again)
    counts=[sum(len(read(f)) for f in (lab/f'D{d}').glob('*.csv')) for d in [647,648,649,650,651,655,656,657,659]]
    print('untraced',counts,sum(counts))
    assert counts==[210,252,252,252,540,96,54,120,130]
