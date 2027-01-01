from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
def read(p):
    with open(p,newline='') as f:return list(csv.DictReader(f))
known={r['panel']:r['sha256'] for r in read(lab.parent/'desktop-r155/runs.csv') if r['arm']=='app3' and r['mode']=='full'}
def load(i,arms,rounds,panels=sorted(known)):
    if panels!=['suffix','prefix']:assert dict(line.split() for line in (lab/f'D{i}.sha256').read_text().splitlines())=={k:known[k] for k in panels}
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
a=load(349,[0,250,2000],2,['01-easy','03-hard'])
events=list(csv.reader((lab/'events.csv').read_text().splitlines()))
assert len(events)==12*len(a)
for x in a:
    label=[x['panel'],str(x['round']),str(x['arm']),x['pass']]
    r=[e for e in events if e[:4]==label]
    assert len(r)==12 and r[-1][4:6]==['small','989']
    if x['panel']=='01-easy':
        f=next(y for y in r if y[4]=='6')
        print('id6',*label,(int(f[7])-int(f[6]))/1000,(int(f[9])-int(f[8]))/1000)
b=load(350,[210,213,214,215],1)
c=load(351,[210,213,214,215],1)
assert [(x['panel'],x['arm']) for x in b if x['pass']=='fresh']==[(x['panel'],x['arm']) for x in c[::-1] if x['pass']=='fresh']
for arm in [213,214,215]:pairs(b+c,210,arm)
d=load(352,[210,216,217,218],1)
for arm in [216,217,218]:pairs(d,210,arm)
clean=load(353,[210,219],2)
second=load(355,[210,219],2)
for rows in (clean,second):ordered(rows)
assert [(r['panel'],r['arm']) for r in clean if r['round']==1 and r['pass']=='fresh']==[(r['panel'],r['arm']) for r in second[::-1] if r['round']==1 and r['pass']=='fresh']
pairs(clean+second,210,219)
real=[]
for run in (356,357):
    rows=load(run,[210,219],3,['suffix','prefix'])
    assert (lab/f'layout{run}.txt').read_text().splitlines()==[
        'total=189502248 big=7 big_bytes=176085840 small=505',
        *(['suffix suffix=505 bytes=21730088','prefix'] if run==356 else ['prefix','suffix suffix=505 bytes=21730088'])]
    real.extend(rows)
for panel in ('suffix','prefix'):
    for k in (1,2,3):
        order=[x['arm'] for x in real if x['panel']==panel and x['round']==k and x['pass']=='fresh']
        assert order==order[::-1] and set(order)=={210,219}
pairs(real,210,219)
s=(lab/'safety.txt').read_text().splitlines()
assert s[0].startswith('sourceFiles=1240 bytes=505346424 base=')
assert all(f'blocked={n} open_error=1 published=0 temporary=0' in s for n in ('0000','0900','1100','1190'))
assert any('temporary_before_restart=1 temporary_after_restart=0 archive_equal=1' in v for v in s)
assert all(f'threads={n} archive_equal=1' in s for n in (1,3,4,5,8,32))
assert 'release_restored=1240 byte_exact=1 timestamps=1 empty_dir=1' in s
assert all(f'{c} rejected=1 published=0 temp=0 source_preserved=1' in s for c in ('edit','delete','resize','replace'))
assert s[-1]=='after_changes archive_equal=1'
assert (lab/'suffix.txt').read_text().splitlines()==[f'n={n} workers={w} ahead={w>=8 and n>=128} clean_equal=1 proof_equal=1' for n in (127,128,129) for w in (7,8,20)]+['locked_suffix=129 rejected=1 published=0 temp=0']
print('Recovery, changes, suffix routing and locked tail verified')
assert (lab/'limits.txt').read_text().splitlines()==[
    'delta=-1 ahead=True bytes_equal=1','delta=0 ahead=True bytes_equal=1',
    'trial read_failed=1 published=0 temp=0','proof read_failed=1 published=0 temp=0',
    'unlocked_exact=1','delta=1 ahead=False bytes_equal=1','comparator_rejects_edit_and_wrong_length=1']
assert sum(map(len,[a,b,c,d,clean,second,real]))==232
print('32 MiB, byte lock, comparator and 232 timed rows checked')
