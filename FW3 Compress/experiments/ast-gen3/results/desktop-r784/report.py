from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
old=lab.parent/'desktop-r558'
source=(lab.parent/'desktop-r329/report.py').read_text()
exec(source[source.index('def read('):source.index("if __name__")].replace('491,490,492','604,606,607,608'))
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
def profile(p):
    data=read(lab/f'D696/{p}-20.csv')
    assert [int(x['id']) for x in data]==list(range(1024))
    assert len({sig(x) for x in data})==1
    v=[int(x['value']) for x in data]
    n=sum(v[:256])
    assert n==sum(v[256:512])==sum(v[810:826])==sum(v[830:863])==sum(v[870:903])==sum(v[910:943])
    assert all(n==v[i]+v[i+1] for i in range(768,810,2))
    if not n:return
    pct=lambda x:round(100*x/n,1)
    print(p,n,v[950],*[pct(v[i]) for i in range(769,810,2)],'runs4+',pct(sum(v[814:826])))
    print('bins',*[pct(sum(v[j:256:4])) for j in range(4)],'short',*[pct(v[910+i]) for i in range(1,9)],'d<32',pct(sum(v[910:942])))
if __name__=='__main__':
    panels='01-easy 02-medium original repository libraries managed inf legacy32 jumbo raster'.split()
    for p in panels:profile(p)
    guards=read(lab/'D697/check.csv')
    assert [(int(x['trial']),int(x['valid']),int(x['invalid'])) for x in guards]==[(i,654474,1882624) for i in range(1,9)]
    print('guards ok')
    dev='01-easy 02-medium original repository managed raster'.split()
    tiny=group(698,dev,20,6,'012345678')
    serial=group(699,dev,1,4,'0851')
    records=group(700,dev,20,6,'087654321')
    packed1=group(701,'01-easy 02-medium original managed'.split(),1,3,'0347')
    suite='01-easy 02-medium original repository managed raster libraries jumbo inf legacy32 components fonts drivers eng late unseen wide wow sysapps nls 03-hard 04-random'.split()
    def review(g):
        for p,h in g.items():
            a,b=[st.median(r['restore'] for r in rows) for rows in h.values()]
            print(p,round(a,3),round(b,3),round(100*(1-b/a),2),sum(x['restore']>y['restore'] for x,y in zip(h[0],h[1])))
        for pool in [g,{p:h for p,h in g.items() if p in dev},{p:h for p,h in g.items() if p not in dev}]:
            if pool:sums(pool)
    full=group(702,suite,20,10,'10')
    review(full)
    cpus='01-easy 02-medium original repository managed raster libraries jumbo legacy32 components drivers wow'.split()
    one=group(703,cpus,1,6,'01')
    review(one)
    batches=group(704,dev,20,5,'012345678')
    batches1=group(705,'01-easy 02-medium original managed'.split(),1,3,'0218')
    assert read(lab/'D706/bounds.csv')==[guards[-1]]
    def valid(d):
        assert read(lab/f'D{d}/valid.csv')==[dict(cases='239',changed='0',decoded='956',rejected='1195')]
    valid(706)
    print('standalone guards ok')
    release='04-random 03-hard nls sysapps wow wide unseen late eng drivers fonts components legacy32 inf jumbo libraries raster managed repository original 02-medium 01-easy programs wowexe holdout ttc mof locale images middle'.split()
    clean=group(707,release,20,10,'01')
    review(clean)
    for p in suite:assert sig(clean[p][0][0])==sig(full[p][0][0])
    sums({p:h for p,h in clean.items() if p not in suite})
    single=group(708,cpus,1,5,'10')
    review(single)
    for p in cpus:assert sig(single[p][0][0])==sig(one[p][0][0])
    patterns='dense period long small'.split()
    synth={w:group(709,patterns,w,5,'01') for w in (20,1)}
    for g in synth.values():review(g)
    valid(710)
    print('batch frame guards ok')
    def details(g):
        print('raw wire',*[sum(h[0][0][k] for h in g.values()) for k in ('raw','bytes')])
        print('median sums',*[round(sum(st.median(r['restore'] for r in h[a]) for h in g.values()),3) for a in (0,1)])
        print('max process WS',max(r['peak'] for h in g.values() for v in h.values() for r in v))
        n=len(next(iter(g.values()))[0])
        for i in (0,1):
            print('order',i)
            sums({p:{a:v[i::2] for a,v in h.items()} for p,h in g.items()})
    details(clean)
    details(single)
    for p in panels:
        assert sig(read(lab/f'D696/{p}-20.csv')[0])==sig(clean[p][0][0])
    print('command count',sum(sum(int(x['value']) for x in read(lab/f'D696/{p}-20.csv')[:256]) for p in panels))
    duel={w:group(711,cpus,w,5,'10') for w in (20,1)}
    for w,g in duel.items():
        for p,h in g.items():assert sig(h[0][0])==sig((clean if w==20 else single)[p][0][0])
        review(g)
    chunks=group(712,release,20,8,'10')
    for p,h in chunks.items():assert sig(h[0][0])==sig(clean[p][0][0])
    review(chunks)
    valid(713)
    assert read(lab/'D713/serial.csv')==read(lab/'D713/valid.csv')
    print('dual entry tests OK')
    final=group(714,release+['winexe'],20,8,'01')
    for p,h in final.items():
        ref=clean[p][0][0] if p in clean else read(lab.parent/'desktop-r688/D673/winexe-20.csv')[0]
        assert sig(h[0][0])==sig(ref)
    review(final)
    details(final)
    for part in (release,release[:2],['01-easy','02-medium','03-hard','04-random']):
        sums({p:final[p] for p in part})
    final1=group(715,cpus,1,4,'01')
    for p,h in final1.items():assert sig(h[0][0])==sig(single[p][0][0])
    review(final1)
    details(final1)
    assert read(lab/'D716/valid.csv')==[dict(cases='672',changed='0',decoded='4032',rejected='3360',dropped='2688',equal='0')]
    print('small frames OK')
    strict=group(717,'01-easy 02-medium 03-hard 04-random original repository managed drivers raster components'.split(),20,6,'10')
    for p,h in strict.items():assert sig(h[0][0])==sig(final[p][0][0])
    def pack(g):
        vals=[sum(st.mean(r['pack'] for r in h[a]) for h in g.values()) for a in (0,1)]
        print('pack',*[round(x,3) for x in vals],round(100*(1-vals[1]/vals[0]),2),sum(a['pack']>b['pack'] for h in g.values() for a,b in zip(h[0],h[1])))
    review(strict)
    details(strict)
    pack(strict)
    common={p:h for p,h in strict.items() if p[0]=='0'}
    sums(common)
    pack(common)
    for p,h in common.items():
        print('main',p,h[0][0]['bytes'],*[round(st.median(r[k] for r in h[a]),3) for k in ['pack','restore'] for a in (0,1)])
