from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
def read(p):
    with open(p,newline='') as f:return list(csv.DictReader(f))
known={r['panel']:r['sha256'] for r in read(lab.parent/'desktop-r155/runs.csv') if r['arm']=='app3' and r['mode']=='full'}
def load(i,arms,rounds,panels=sorted(known)):
    if 'wrapped' in panels:
        sizes=list(map(int,(lab/f'D{i}.layout').read_text().strip().split(',')))
        assert len(sizes)==3 and sizes[0]>=80<<20 and sizes[2]>=320<<20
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
def diag(i,arms,n,panels=sorted(known)):
    from types import SimpleNamespace as Row
    data=load(i,arms,n,panels)
    with open(lab/f'D{i}.events') as f: events=list(csv.reader(f))
    assert len(events)==len(data)*8
    for z in data:
        panel,k,arm,t=(z[x] for x in ['panel','round','arm','pass'])
        cols='idx load read plan ready start encode end wait write sent jobs scans prep'.split()
        g=[Row(**dict(zip(cols,map(int,x[4:]),strict=True))) for x in events if x[:4]==[panel,str(k),str(arm),t]]
        assert [x.idx for x in g]==list(range(8))
        assert all(x.load<=x.read<=x.plan<=x.ready<=x.start<=x.encode<=x.end<=x.wait<=x.write<=x.sent for x in g)
        assert all(y.end<=x.start and y.sent<=x.write for y,x in zip(g,g[1:]))
        fields=[g[0].start,sum(x.end-x.encode for x in g),sum(x.write-x.wait for x in g),g[-1].sent-g[-1].write]
        for name in ('read','plan','ready','start'):
            fields.append(sum(max(0,getattr(x,name)-max(y.write, getattr(x,dict(read='load',plan='read',ready='plan',start='ready')[name]))) for y,x in zip(g,g[1:])))
        print(panel,t,arm,'defer',sum(not x.prep for x in g[1:]),'scan',sum(x.scans for x in g),*[round(x/1000,1) for x in fields],round(z['ms'],1))
    return data

def signal(i,panels):
    with open(lab/f'D{i}.events') as f:events=list(csv.reader(f))
    for p in panels:
        for t in ('fresh','repeat'):
            s=[r for r in events if r[:4]==[p,'1','254',t]]
            assert s and s[0][4]=='select'
            raw,packed=map(int,s[0][5:])
            assert raw==80<<20
            on=packed>=raw*3//4
            assert len(s)==1+on
            if on:
                assert s[1][4]=='finish' and 0<=int(s[1][6])<=int(s[1][5])
            print(i,p,t,round(100*packed/raw,3),'direct' if on else 'buffered',*s[-1][5:])
def audit():
    diag(409,[219,251],1)
    screen(410,[219,252,253],1)
    a=load(411,[219,253],2)
    ordered(a);pairs(a,219,253)
    b=load(412,[219,254],2)
    c=load(413,[219,254],2)
    ordered(b);ordered(c)
    pairs(b+c,219,254)
    for arm in (219,254):
        for t in ('fresh','repeat'):
            print(arm,t,'means',*[round(st.mean(r['ms'] for r in b+c if r['arm']==arm and r['pass']==t and r['panel']==p),2) for p in sorted(known)])
    load(415,[254],1)
    signal(415,sorted(known))
    sets=['prefix','suffix']
    d=load(416,[219,254],2,sets)
    e=load(417,[219,254],2,sets)
    ordered(d);ordered(e)
    pairs(d+e,219,254)
    diag(418,[219,254],2,['03-hard','04-random'])
    with open(lab/'D418.events') as f:times=list(csv.reader(f))
    for panel in ('03-hard','04-random'):
        for t in ('fresh','repeat'):
            for arm in ('219','254'):
                using=[r for r in times if r[0]==panel and r[3]==t and r[2]==arm]
                print('join',panel,t,arm,sum(int(r[13])-int(r[12]) for r in using)/2000)
    s=(lab/'D414.safety.txt').read_text()
    assert s.count('open_error=1 published=0 temporary=0')==4 and s.count('source_preserved=1')==4
    assert 'temporary_after_restart=0 archive_equal=1' in s and 'byte_exact=1 timestamps=1 empty_dir=1' in s
    for w in [1,3,4,5,8,32]:assert f'threads={w} archive_equal=1' in s
    edge=(lab/'D414.edge.txt').read_text()
    assert edge.count('equal=1 source=1')==12
    for key in ('packet','header','trim'):assert f'inject={key} disk_full=112 published=0 temp=0 source=1' in edge
    for n in (4095,0,1):assert f'tail={n} equal=1' in edge
    for m in (128,160):
        for j in (-1,0,1):assert f'n={(m<<20)+j} ' in edge
    print('edge and recovery passed')

    mixed=['wrapped','packed_first','raw_first']
    f=load(419,[219,254],2,mixed)
    ordered(f);pairs(f,219,254)
    load(420,[254],1,mixed)
    signal(420,mixed)
    load(421,[254],1,sets)
    signal(421,sets)
    assert (lab/'D423.recheck.txt').read_text().strip()=='D422 exact=1'
    stop=(lab/'D423.edge.txt').read_text().strip()
    assert 'before=1 after=0 source=1 equal=1 restored=1' in stop
    assert 0<int(stop.split()[0].split('=')[1])<200000000
    lines=(lab/'inventory.txt').read_text().splitlines()
    jobs={}
    for line in lines:
        if len(line)==4 and line.startswith('D'):
            job=jobs[int(line[1:])]={}
        else:
            h,name=line.split()
            assert len(bytes.fromhex(h))==32
            job[name]=h
    assert set(jobs)==set(range(409,424))
    for runs in [[412,413,414,416,417,419,422,423],[415,420,421],[410,411]]:
        assert len({jobs[i]['trial.exe'] for i in runs})==1
    assert all(jobs[i]['ref.exe']==jobs[i]['trial.exe'] for i in (409,418))
    assert len({jobs[i]['ref.exe'] for i in [410,411,412,413,416,417,419]})==1
    print('PASS',sum(len(read(lab/f'D{i}.csv')) for i in jobs if i not in (414,422,423)),'verified timing rows')
if __name__=='__main__':
    if not __debug__:raise RuntimeError('assertions required')
    audit()
