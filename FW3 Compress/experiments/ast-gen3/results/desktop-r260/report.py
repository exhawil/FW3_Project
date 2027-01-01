from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
def read(p):
    with open(p,newline='') as f:return list(csv.DictReader(f))
known={r['panel']:r['sha256'] for r in read(lab.parent/'desktop-r155/runs.csv') if r['arm']=='app3' and r['mode']=='full'}
def load(i,arms,rounds,panels=sorted(known)):
    if 'wrapped' in panels or 'easy_lead' in panels:
        sizes=list(map(int,(lab/f'D{i}.layout').read_text().strip().split(',')))
        assert (sizes==[142970385,118627482,337004744] if 'wrapped' in panels else sizes==[200000000]*3)
        base=[line.split() for line in (lab/f'D{i}.sha256').read_text().splitlines()]
        assert sorted(p for p,h in base)==sorted(panels) and all(len(bytes.fromhex(h))==32 for p,h in base)
    elif 'suffix' not in panels:assert dict(line.split() for line in (lab/f'D{i}.sha256').read_text().splitlines())=={k:known[k] for k in panels}
    else:
        assert (lab/f'D{i}.layout').read_text().splitlines()[0]=='total=189502248 big=7 big_bytes=176085840 small=505'
        base=[line.split() for line in (lab/f'D{i}.sha256').read_text().splitlines()]
        assert sorted(p for p,h in base)==sorted(panels)
        assert all(len(h)==64 and len(bytes.fromhex(h))==32 for p,h in base)
    rows=read(lab/f'D{i}.csv')
    seen=set()
    for x in rows:
        x['run']=i
        for k in ('arm','round','peak','handles'):x[k]=int(x[k])
        for k in ('ms','cpu'):x[k]=float(x[k])
        assert x['ms']>0 and x['peak']>0 and x['handles']>0
        seen.add((x['arm'],x['round'],x['pass'],x['panel']))
    assert len(seen)==len(rows) and seen=={(a,r,t,p) for a in arms for r in range(1,rounds+1) for t in ('fresh','repeat') for p in panels}
    return rows
def screen(i,arms,rounds,panels=sorted(known)):
    data=load(i,arms,rounds,panels)
    for arm in arms:
        rows=[x for x in data if x['arm']==arm]
        print(i,arm,*[round(sum(x[k] for x in rows if x['pass']==t),2) for k in ('ms','cpu') for t in ('fresh','repeat')],max(x['handles'] for x in rows))
def pairs(rows,ref,trial):
    print('control',ref,'vs',trial)
    for pas in ['fresh','repeat']:
        allrows=[x for x in rows if x['pass']==pas]
        for setname in sorted({x['panel'] for x in allrows})+['all']:
            r=[x for x in allrows if setname=='all' or x['panel']==setname]
            a,b=[{(x['run'],x['panel'],x['round']):x for x in r if x['arm']==arm} for arm in (ref,trial)]
            assert a and a.keys()==b.keys()
            def vals(k):return [[m[i][k] for i in a] for m in (a,b)]
            p,q=vals('ms')
            cuts=[100*(1-y/x) for x,y in zip(p,q)]
            print(pas,setname,*[round(t,3) for t in [sum(p),sum(q),100*(1-sum(q)/sum(p)),st.median(cuts)]],sum(v>0 for v in cuts),len(cuts))
            if setname=='all':
                print('handles',*[max(v) for v in vals('handles')],'MiB',*[round(max(v)/2**20,2) for v in vals('peak')],'CPU',*[round(sum(v),2) for v in vals('cpu')])
def ordered(rows):
    for panel in {x['panel'] for x in rows}:
        arms=[[x['arm'] for x in rows if x['panel']==panel and x['pass']=='fresh' and x['round']==k] for k in [1,2]]
        assert arms[0]==arms[1][::-1]
    print('reversed pairs confirmed',rows[0]['run'])

small=['01-easy','02-medium']
mix=['wrapped','packed_first','raw_first']
ind=['easy_lead','hard_lead','mixed_lead','easy_tail']
def cost(i,arms,n,panels):
    data=load(i,arms,n,panels)
    with open(lab/f'D{i}.events') as f:events=list(csv.reader(f))
    seen=set()
    for x in data:
        key=(x['panel'],str(x['round']),str(x['arm']),x['pass'])
        items=[list(map(int,row[4:])) for row in events if tuple(row[:4])==key]
        assert items and len(items)==len(set(e[0] for e in items))
        x.update(open=0,demand=0,wait=0,inspect=0,reads=0,ahead=0)
        for idx,size,beg,end,first,last,request,done,pages in items:
            assert beg<=end<=done and request<=done and first<=last<=done
            if pages:
                assert x['arm']==258 and pages in (1,2) and end<=first
            x['open']+=end-beg
            x['demand']+=done-request
            x['wait']+=max(0,last-max(first,request))
            x['inspect']+=last-first
            x['reads']+=pages
            x['ahead']+=int(end<request)
            seen.add(key+(idx,))
    assert len(seen)==len(events)
    for t in ['fresh','repeat']:
        for arm in arms:
            m=[x for x in data if x['arm']==arm and x['pass']==t]
            print(i,t,arm,'ms, ahead, pages, open, demand, inspect, blocked',*[round(st.mean(x[k] for x in m)/(1 if k in ('ms','ahead','reads') else 1000),4) for k in ('ms','ahead','reads','open','demand','inspect','wait')])
    for u,v in zip(arms,arms[1:]):pairs(data,u,v)
    return data

def engine(i,name,w,n,order):
    rows=read(lab/f'D{i}/{name}-{w}.csv')
    assert len(rows)==(n+1)*len(order)
    blocks={}
    for r in rows:
        for k in ('threads','arm','trial','raw','bytes','peak','jobs','links','saved','depth'):r[k]=int(r[k])
        for k in ('pack','restore'):r[k]=float(r[k])
        assert r['threads']==w and r['bytes']>0 and r['pack']>0 and r['restore']>0
        blocks.setdefault(r['trial'],[]).append(r['arm'])
    order=list(map(int,order))
    assert sorted(blocks)==list(range(-1,n))
    for j,arms in blocks.items():
        at=max(j,0)%len(order)
        assert arms==order[at:]+order[:at]
    assert len({(r['raw'],r['source'],r['jobs'],r['links'],r['saved'],r['depth']) for r in rows})==1
    series={}
    for a in order:
        data=[r for r in rows if r['arm']==a]
        assert len({(r['bytes'],r['wire']) for r in data})==1
        series[a]=[r for r in data if r['trial']>=0]
    ctrl=series[0]
    archive=lab.parent/'desktop-r228/D387'/f'{name}-20.csv'
    if archive.exists() and i!=452:
        original=read(archive)[0]
        assert all(str(ctrl[0][k])==original[k] for k in ('bytes','wire','source','raw'))
    print(i,name,w,'primary',ctrl[0]['bytes'],'jobs',ctrl[0]['jobs'],'depth',ctrl[0]['depth'])
    for arm in sorted(order):
        s=series[arm]
        measurements=[]
        for key in ('pack','restore'):
            gains=[100*(1-y[key]/x[key]) for x,y in zip(ctrl,s)]
            measurements.extend([round(st.median(r[key] for r in s),3),round(st.median(gains),2),sum(g>0 for g in gains)])
        print(arm,ctrl[0]['bytes']-s[0]['bytes'],s[0]['wire'],*measurements)
    return series


if __name__=='__main__':
    cost(443,[254,255,258],3,['easy_lead','mixed_lead'])
    cost(444,[255,258],4,['02-medium'])
    load(445,[261],1,ind)
    with open(lab/'D445.events') as f:
        probes=list(csv.reader(f))
    choices=[row for row in probes if row[4]!='probe']
    assert len(choices)==8 and all(row[-1]=='1' for row in choices)
    y=load(446,[257,261],2,ind)
    ordered(y)
    pairs(y,257,261)
    medium=engine(447,'02-medium',20,6,'012345')
    serial=engine(448,'02-medium',1,3,'054321')
    cases={'02-medium':medium}
    for p in '01-easy libraries managed programs drivers'.split():
        cases[p]=engine(449,p,20,4,'0135')
    def sig(s):
        return tuple(s[0][k] for k in ('raw','source','bytes','wire'))
    for arm in medium:
        assert sig(medium[arm])==sig(serial[arm])
    for p in cases:
        r=engine(450,p,20,6,'10')
        assert sig(r[0])==sig(cases[p][0]) and sig(r[1])==sig(cases[p][3])
    for p in ('02-medium','libraries','drivers'):
        r=engine(451,p,1,4,'01')
        assert sig(r[0])==sig(cases[p][0]) and sig(r[1])==sig(cases[p][3])
    for p in ('02-medium','libraries','01-easy'):
        r=engine(452,p,20,6,'012345')
        assert all(sig(v)==sig(cases[p][3]) for v in r.values())

    for p in 'managed programs 03-hard 01-easy libraries 02-medium'.split():
        r=engine(453,p,20,6,'430')
        assert all(sig(v)==sig(r[0]) for v in r.values())

    for p in '02-medium libraries managed 01-easy programs drivers 03-hard 04-random'.split():
        r=engine(454,p,20,8,'01')
        if p in cases:assert sig(r[1])==sig(cases[p][3])
    def summarize(run,panels,n,arms,w=20):
        active=[]
        for p in panels.split():
            r=engine(run,p,w,n,arms)
            assert sig(r[0])==sig(r[1])
            if r[0][0]['depth']==4:active.extend(zip(r[0],r[1]))
        for k in ('pack','restore'):
            old,new=[sum(t[i][k] for t in active) for i in (0,1)]
            d=[100*(1-b[k]/a[k]) for a,b in active]
            print('active',run,k,round(old,3),round(new,3),round(100*(1-new/old),3),round(st.median(d),3),sum(x>0 for x in d),len(d))
    summarize(455,'libraries 02-medium 01-easy managed late wow fonts',10,'10')
    summarize(456,'wow late managed 01-easy 02-medium libraries 03-hard 04-random',12,'01')
    summarize(457,'02-medium libraries 01-easy managed',6,'10',8)
    for w in (16,20):
        summarize(458,'02-medium libraries 01-easy managed wow late',8,'10',w)
    rows=sum(len(read(p)) for p in lab.glob('D*/*.csv'))
    timed=sum(sum(int(r['trial'])>=0 for r in read(p)) for p in lab.glob('D*/*.csv'))
    cli=sum(len(read(p)) for p in lab.glob('D*.csv'))
    print('CLI passes',cli,'resident restores',rows,'measured',timed)

    summarize(459,'late wow managed 01-easy libraries 02-medium',10,'01')
    trials=[]
    for p in ('02-medium','libraries','01-easy','managed','wow','late'):
        samples=[]
        fingerprints=set()
        for i in (455,456,458,459):
            rows=read(lab/f'D{i}/{p}-20.csv')
            assert all(r['depth']=='4' for r in rows)
            fingerprints.update((r['source'],r['wire'],r['raw'],r['bytes']) for r in rows)
            a,b=[[r for r in rows if r['arm']==str(arm) and int(r['trial'])>=0] for arm in (0,1)]
            assert [r['trial'] for r in a]==[r['trial'] for r in b]
            samples.extend(zip(a,b))
        assert len(fingerprints)==1 and len(samples)==40
        trials.extend(samples)
        gains=[100*(1-float(y['pack'])/float(x['pack'])) for x,y in samples]
        print('pooled',p,round(st.median(gains),3),sum(v>0 for v in gains),len(gains))
    for k in ('pack','restore'):
        a,b=[sum(float(pair[j][k]) for pair in trials) for j in (0,1)]
        print('total',k,round(a,3),round(b,3),round(100*(1-b/a),3),sum(float(y[k])<float(x[k]) for x,y in trials),len(trials))
