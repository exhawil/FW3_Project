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
def verify_log(i,rows):
    with open(lab/f'D{i}.events') as f:
        events=list(csv.reader(f))
    def key(x):return (x['panel'],str(x['round']),str(x['arm']),x['pass'])
    main={tuple(r[:4]):list(map(int,r[4:])) for r in events if r[4]!='probe'}
    assert len([r for r in events if r[4]!='probe'])==len(main)==len(rows)
    assert main.keys()=={key(x) for x in rows}
    out={}
    for k,(raw,packed,extra,on) in main.items():
        assert raw==80<<20 and packed>0 and 0<=extra<=610000000
        before=(packed>=raw-raw//4)
        assert on==int(before or (k[2]!='258' and extra>=2*raw))
        probes=[list(map(int,r[5:])) for r in events if r[4]=='probe' and tuple(r[:4])==k]
        for idx,size,j,score,same,hits,after in probes:
            assert 0<=idx<16 and size>=64<<20 and j in {0,1} and 0<=same<=4096 and 0<=hits<=1024
        if i in [428,432]:
            assert len(set((q[0],q[2]) for q in probes))==len(probes)
            assert all(sum(v[0]==q[0] for v in probes)==2 for q in probes if q[2]==1)
        out[k]=on
        print(i,*k,'wire',packed,'estimate',extra,'old',int(before),'new',on,'probes',len(probes))
    return out

def pair_run(i,sets=mix,n=2,a=254,b=257):
    r=load(i,[a,b],n,sets)
    if n==2:ordered(r)
    return r
def combined(i,j,sets):
    x=pair_run(i,sets)
    y=pair_run(j,sets)
    for p in sets:
        def order(r):
            return [q['arm'] for q in r if q['panel']==p and q['pass']=='fresh']
        assert order(x)==[511-q for q in order(y)]
    pairs(x+y,254,257)
    return x+y
def report():
    for run,a,b in [(424,219,253),(425,254,255),(427,254,256)]:
        pairs(pair_run(run,mix,2,a,b),a,b)
    verify_log(426,load(426,[256],1,mix))
    verify_log(428,load(428,[257],1,mix))
    load(430,[257],1,ind) # initial diagnostic had no event log
    verify_log(432,load(432,[257],1,ind))
    mixed=combined(429,433,mix)

    groups=combined(431,437,ind)
    print('all mixed')
    pairs(mixed+groups,254,257)
    print('standard')
    standard=combined(434,438,sorted(known))
    print('cross selection, only cases with changed writer in independent diagnostic runs')
    selected=[r for r in mixed+groups if r['panel'] in ('raw_first','easy_lead','mixed_lead')]
    pairs(selected,254,257)
    print('single executable writer toggle')
    iso=pair_run(435,['easy_lead','mixed_lead'],2,258,257)
    logs=verify_log(435,iso)
    assert all(on==int(k[2]=='257') for k,on in logs.items())
    pairs(iso,258,257)
    print('standard decisions')
    verify_log(439,load(439,[257],1))
    edge=(lab/'D436.edge.txt').read_text()
    assert edge.count('rejected=1 published=0')==5
    assert all(k in edge for k in ('lock0','lock1','lock2','probe1','probe2'))
    assert 'pending=1' in edge and 'source=1 restore=1 temporary=0' in edge
    assert 'logged,20,83886080,4283967,200000000,1' in (lab/'D436.meters.csv').read_text()
    assert all(f'threads={w} equal=1' in edge for w in (1,3,4,8,20,32))
    s=(lab/'D436.safety.txt').read_text()
    assert s.count('open_error=1 published=0 temporary=0')==4 and s.count('source_preserved=1')==4
    assert 'temporary_after_restart=0 archive_equal=1' in s and 'byte_exact=1 timestamps=1 empty_dir=1' in s
    for w in [1,3,4,5,8,32]:assert f'threads={w} archive_equal=1' in s
    print('R259')
    pairs(pair_run(440,sorted(known),2,254,259),254,259)
    pairs(pair_run(441,ind,2,254,259),254,259)
    verify_log(442,load(442,[259],1))
    assert ',probe,' not in (lab/'D442.events').read_text()
    files={}
    for entry in (lab/'inventory.txt').read_text().splitlines():
        if entry.startswith('D') and len(entry)==4:
            job=files[int(entry[1:])]={}
        else:
            h,n=entry.split()
            assert len(bytes.fromhex(h))==32
            job[n]=h
    assert set(files)==set(range(424,443))
    assert files[440]['trial.exe']==files[441]['trial.exe']
    assert files[435]['ref.exe']==files[435]['trial.exe']
    assert len({files[i]['trial.exe'] for i in [429,431,433,434,436,437,438]})==1
    assert len({files[i]['trial.exe'] for i in [428,430,432,439]}|{files[436]['audit.exe']})==1
    assert len({files[i]['ref.exe'] for i in [425,427,429,431,433,434,437,438,440,441]})==1
    print('PASS',sum(len(read(lab/f'D{i}.csv')) for i in files if i!=436),'verified rows')
if __name__=='__main__':
    if not __debug__:raise RuntimeError('enable assertions')
    report()
