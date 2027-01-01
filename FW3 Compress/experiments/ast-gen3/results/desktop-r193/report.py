from pathlib import Path
import csv,statistics as st
lab=Path(__file__).resolve().parent
def csvrows(p):
    with p.open(newline='') as f:
        return list(csv.DictReader(f))
known={r['panel']:r['sha256'] for r in csvrows(lab.parent/'desktop-r155/runs.csv') if r['arm']=='app3' and r['mode']=='full'}
def load(run):
    if run not in (334,335):
        assert dict(line.split() for line in (lab/f'D{run}.sha256').read_text().splitlines())==known
    rows=csvrows(lab/f'D{run}.csv')
    assert len(rows)==len(set((x['panel'],x['round'],x['pass'],x['arm']) for x in rows))==(16 if run in (334,335) else 24 if run==329 else 32)
    for x in rows:
        assert x['pass'] in ['fresh','repeat'] and float(x['ms'])>0
        assert x['panel'] in (['windows'] if run in (334,335) else known)
        x['run']=run
    return rows
def compare(rows,arm=198):
    for state in ('fresh','repeat'):
        data=[r for r in rows if r['pass']==state]
        for panel in sorted(set(x['panel'] for x in data))+['all']:
            items=[x for x in data if x['panel']==panel or panel=='all']
            a,b=[{(x['run'],x['panel'],x['round']):x for x in items if x['arm']==str(arm)} for arm in (192,arm)]
            assert a and a.keys()==b.keys() and 2*len(a)==len(items)
            def values(k):
                return [[float(d[i][k]) for i in a] for d in (a,b)]
            p,q=values('ms')
            paired=[100*(1-y/x) for x,y in zip(p,q)]
            growth=[(y-x)/2**20 for x,y in zip(*values('peak'))]
            print(state,panel,*[round(v,3) for v in [st.median(p),st.median(q),st.median(paired),sum(p),sum(q),100*(1-sum(q)/sum(p)),st.median(growth)]],sum(v>0 for v in paired),len(p))
            if panel=='all':
                print('handles median',*(st.median(v) for v in values('handles')),'median delta',st.median(y-x for x,y in zip(*values('handles'))))
                print('max handles',*[max(v) for v in values('handles')],'peak MiB',*[round(max(v)/2**20,2) for v in values('peak')],'cpu',*[round(sum(v),1) for v in values('cpu')])
for i in (328,329):
    r=load(i)
    for arm in sorted(set(x['arm'] for x in r)):
        print('handles',arm,max(int(x['handles']) for x in r if x['arm']==arm))
        print(i,arm,*[round(sum(float(x[k]) for x in r if x['arm']==arm and x['pass']==pas),2)
           for pas in ('fresh','repeat') for k in ('ms','cpu')])
allrows=[]
for i in (330,332):
    rows=load(i)
    for p in known:
        seq=[x['arm'] for x in rows if x['pass']=='fresh' and x['panel']==p]
        assert seq in (['192','198','198','192'],['198','192','192','198'])
    allrows.extend(rows)
compare(allrows)
if (lab/'D334.csv').exists():compare(load(334))
print('R199')
if (lab/'D335.csv').exists():compare(load(335),199)
budget=[]
for i in (336,338):
    rows=load(i)
    for p in known:
        seq=[x['arm'] for x in rows if x['pass']=='fresh' and x['panel']==p]
        assert seq in (['192','199','199','192'],['199','192','192','199'])
    budget.extend(rows)
if budget:compare(budget,199)
for baseline,candidate,arm in [(330,332,'198'),(336,338,'199')]:
    f,g=load(baseline),load(candidate)
    for panel in known:
        for step in ['fresh','repeat']:
            a,b=[[r['arm'] for r in run if r['pass']==step and r['panel']==panel] for run in (f,g)]
            assert a[0]!=b[0] and len(a)==len(b)==4
            assert all(set(pair)=={'192',arm} for pair in zip(a,b))
    print('control order verified',baseline,candidate)
for s in ('check.txt','check199.txt'):
    t=(lab/s).read_text()
    for case in ('edit','replace','delete','resize'):
        assert case+' rejected=1 published=0 temp=0 source_preserved=1' in t
    assert 'temporary_after_restart=0 archive_equal=1' in t
    assert 'release_restored=1240 byte_exact=1 timestamps=1 empty_dir=1' in t
    assert 'after_changes archive_equal=1' in t
assert (lab/'boundary.txt').read_text().splitlines()==[f'files={n} dirs=6 earlyClose={n>160} gate_equal=1 trial_equal=1' for n in [159,160,161]]
print('safety and boundaries verified')
