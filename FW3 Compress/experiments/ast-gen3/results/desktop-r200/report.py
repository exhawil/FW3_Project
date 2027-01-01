from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
def read(p):
    with open(p,newline='') as f:return list(csv.DictReader(f))
known={r['panel']:r['sha256'] for r in read(lab.parent/'desktop-r155/runs.csv') if r['arm']=='app3' and r['mode']=='full'}
def load(i,arms,rounds,panels=sorted(known)):
    if panels!=['windows']:assert dict(line.split() for line in (lab/f'D{i}.sha256').read_text().splitlines())=={k:known[k] for k in panels}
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
screen(339,[192,199],2,sorted(known)[:2])
screen(340,[199,201,202,203],2,sorted(known)[:2])
screen(341,[199,204,205,206],1)
screen(342,[199,207,208,209],1)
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
a=load(343,[192,199,210],2)
for ref in [192,199]:pairs(a,ref,210)
def ordered(rows):
    for panel in {x['panel'] for x in rows}:
        arms=[[x['arm'] for x in rows if x['panel']==panel and x['pass']=='fresh' and x['round']==k] for k in [1,2]]
        assert arms[0]==arms[1][::-1]
    print('reversed pairs confirmed',rows[0]['run'])
b=load(345,[192,199,210,211],2)
ordered(b)
for ref in [192,199]:pairs(a+b,ref,210)
for ref in [192,199,210]:pairs(b,ref,211)
c=load(346,[192,199,210,211],2,['windows'])
ordered(c)
for trial in [210,211]:
    for ref in (192,199):pairs(c,ref,trial)
def safety(run):
    data=(lab/f'safety{run}.txt').read_text().splitlines()
    assert data[0].startswith('sourceFiles=1240 bytes=505346424 base=')
    for name in ('0000','0900','1100','1190'):
        assert f'blocked={name} open_error=1 published=0 temporary=0' in data
    for n in [1,3,4,5,8,32]:
        assert f'threads={n} archive_equal=1' in data
    for k in ('edit','replace','delete','resize'):
        assert k+' rejected=1 published=0 temp=0 source_preserved=1' in data
    assert any(x.startswith('kill=observed handles=') and x.endswith(' temporary_before_restart=1 temporary_after_restart=0 archive_equal=1') for x in data)
    assert 'release_restored=1240 byte_exact=1 timestamps=1 empty_dir=1' in data
    assert data[-1]=='after_changes archive_equal=1'
    assert (lab/f'boundary{run}.txt').read_text().splitlines()==[f'files={n} dirs=6 earlyClose={n>160} gate_equal=1 trial_equal=1' for n in [159,160,161]]
    print('safety and boundaries verified',run)
safety(344)
safety(347)
r=load(348,[199,210],2,['01-easy','03-hard'])
ordered(r)
with (lab/'ranges.txt').open() as f:
    parts=list(csv.DictReader(f,delimiter=' '))
assert len(parts)==16
assert {(x['panel'],int(x['round']),x['pass'],int(x['arm'])) for x in parts}=={(x['panel'],x['round'],x['pass'],x['arm']) for x in r}
for x in parts:
    assert int(x['largest_bytes'])==200000000
    assert int(x['ranges'])==(3 if x['arm']=='199' else 19)
for mode in ['fresh','repeat']:
    x,y=[st.mean(int(x['read_wall_us']) for x in parts if x['pass']==mode and x['arm']==arm)/1000 for arm in ('199','210')]
    print(mode,'200MB read windows in ms',x,y,'reduction',round(100*(1-y/x),2))
