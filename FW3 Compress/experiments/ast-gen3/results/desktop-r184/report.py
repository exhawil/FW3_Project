from pathlib import Path
import csv,statistics as st,sys
lab=Path(__file__).resolve().parent
def csvrows(p):
    with p.open(newline='') as f:
        return list(csv.DictReader(f))
known={r['panel']:r['sha256'] for r in csvrows(lab.parent/'desktop-r155/runs.csv') if r['arm']=='app3' and r['mode']=='full'}
def load(run):
    if run!=327:
        assert dict(line.split() for line in (lab/f'D{run}.sha256').read_text().splitlines())==known
    rows=csvrows(lab/f'D{run}.csv')
    assert len(rows)==len(set((x['panel'],x['round'],x['pass'],x['arm']) for x in rows))==(16 if run==327 else 32)
    for x in rows:
        assert x['pass'] in ['fresh','repeat'] and float(x['ms'])>0
        assert x['panel'] in (['windows'] if run==327 else known)
        x['run']=run
    return rows
def compare(rows):
    for state in ('fresh','repeat'):
        data=[r for r in rows if r['pass']==state]
        for panel in sorted(set(x['panel'] for x in data))+['all']:
            items=[x for x in data if x['panel']==panel or panel=='all']
            a,b=[{(x['run'],x['panel'],x['round']):x for x in items if x['arm']==str(arm)} for arm in (148,192)]
            assert a and a.keys()==b.keys() and 2*len(a)==len(items)
            def values(k):
                return [[float(d[i][k]) for i in a] for d in (a,b)]
            p,q=values('ms')
            paired=[100*(1-y/x) for x,y in zip(p,q)]
            growth=[(y-x)/2**20 for x,y in zip(*values('peak'))]
            print(state,panel,*[round(v,3) for v in [st.median(p),st.median(q),st.median(paired),sum(p),sum(q),100*(1-sum(q)/sum(p)),st.median(growth)]],sum(v>0 for v in paired),len(p))
            if panel=='all':
                print('max handles',*[max(v) for v in values('handles')],'peak MiB',*[round(max(v)/2**20,2) for v in values('peak')],'cpu',*[round(sum(v),1) for v in values('cpu')])
for i in (321,322):
    r=load(i)
    for arm in sorted(set(x['arm'] for x in r)):
        assert all(x['opens']=='1000' for x in r)
        print(i,arm,*[round(sum(float(x[k]) for x in r if x['arm']==arm and x['pass']==pas),2)
           for pas in ('fresh','repeat') for k in ('ms','wait_input','engine')])
allrows=[]
for i in (323,326):
    if (lab/f'D{i}.csv').exists():
        rows=load(i)
        for p in known:
            seq=[x['arm'] for x in rows if x['pass']=='fresh' and x['panel']==p]
            assert seq in (['148','192','192','148'],['192','148','148','192'])
        allrows.extend(rows)
compare(allrows)
if (lab/'D327.csv').exists():compare(load(327))
