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
if __name__=='__main__':
    dev='original 01-easy 02-medium 03-hard 04-random libraries fonts managed'.split()
    scan=group(635,dev,20,6,'023458')
    import collections
    def times(d,p,arms,rounds,base):
        rows=read(lab/f'D{d}/{p}-20.csv')
        ref=base[p][0][0]
        assert all((r['source'],r['wire'])==(ref['source'],ref['wire']) for r in rows)
        peaks=collections.defaultdict(list)
        jobs=[{k:int(v) for k,v in r.items() if k not in ('source','wire')} for r in rows]
        for arm in arms:
            vals=[]
            for t in range(rounds):
                subset=[j for j in jobs if j['arm']==arm and j['trial']==t]
                assert len(subset)==ref['jobs']
                groups=collections.defaultdict(list)
                for j in subset:groups[j['batch']].append(j)
                duration=slack=used=0
                for g in groups.values():
                    n=g[0]['elapsed']
                    assert sorted(j['k'] for j in g)==list(range(len(g)))
                    ends=[0]*20
                    for j in g:
                        assert j['elapsed']==n and 0<=j['first']<=j['last']<=n
                        ends[j['worker']]=max(ends[j['worker']],j['last'])
                        used+=j['last']-j['first']
                    duration+=n;slack+=n-st.mean(ends)
                    item=max(g,key=lambda j:j['last'])
                    peaks[arm].append((item['tag'],item['sub']))
                vals.append((len(groups),duration/1e6,slack/1e6,used/20e6))
            print('trace',p,arm,*[round(st.mean(z),3) for z in zip(*vals)],collections.Counter(peaks[arm]).most_common(2))
        return jobs
    traces={p:times(636,p,[0,8],4,scan) for p in dev}
    graph=group(637,dev,20,6,'840')
    ranked=group(638,'02-medium original libraries 01-easy fonts managed'.split(),20,4,'098123456')
    assert read(lab/'D639/check.csv')==[dict(passed='32',rejected='112')]
    other='admx components drivers eng holdout images inf jumbo kor late legacy32 locale middle mof nls programs raster repository ttc unseen wide wow'.split()
    everything=group(640,dev+other,20,8,'10')
    def metrics(pairs):
        for p,h in pairs.items():
            x,y=[st.median(j['restore'] for j in v) for v in h.values()]
            print(p,round(x,3),round(y,3),round(100*(1-y/x),2),sum(i['restore']>j['restore'] for i,j in zip(h[0],h[1])))
        print('raw,encoded',*[sum(h[0][0][k] for h in pairs.values()) for k in ['raw','bytes']])
        sums(pairs)
    metrics(everything)
    sums({p:everything[p] for p in other})
    for active in [True,False]:
        sub={p:g for p,g in everything.items() if (g[0][0]['raw']>80<<20)==active}
        print('active',active,len(sub))
        metrics(sub)
    eight=group(641,dev,8,5,'01')
    metrics(eight)
    for w in (20,1):
        solo={}
        for p in 'original 02-medium 03-hard 04-random libraries repository'.split():
            h={}
            for a in [0,1]:
                rows=read(lab/f'D642/{p}-{w}-{a}.csv')
                assert len(rows)==4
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
    assert read(lab/'D643/check.csv')==[dict(raw='675282944',wire='167790092',passed='8',rejected='32')]
    for w in (20,8,2):
        fresh=group(644,['framework','packages'],w,6,'01')
        metrics(fresh)
    for p in ['02-medium','libraries','original','03-hard']:times(645,p,[0,1],5,everything)
    success=0
    for d in [635,637,638,640,641,642,644]:
        k=sum(len(read(f)) for f in (lab/f'D{d}').glob('*.csv'))
        print('rows',d,k)
        success+=k
    print('untraced',success)
    assert success==336+168+270+540+96+96+84
    for t in range(5):
        rows=[r for r in read(lab/'D645/02-medium-20.csv') if int(r['trial'])==t and int(r['arm'])==1]
        last=max(rows,key=lambda r:int(r['last']))
        print('tail',t,last['idx'],last['k'],last['tag'],last['n'],last['z'],int(last['first'])/1e6,int(last['last'])/1e6)
