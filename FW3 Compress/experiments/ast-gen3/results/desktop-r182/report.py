from pathlib import Path
import csv, statistics as st
lab=Path(__file__).resolve().parent
def get(p):
    with p.open(newline='') as f:
        return list(csv.DictReader(f))
known={r['panel']:r['sha256'] for r in get(lab.parent/'desktop-r155/runs.csv') if r['arm']=='app3' and r['mode']=='full'}
def load(i):
    assert dict(x.split() for x in (lab/f'D{i}.sha256').read_text().splitlines())==known
    rows=get(lab/f'D{i}.csv')
    for row in rows:
        assert row['panel'] in known and None not in row
        row['run']=i
        for field in list(row):
            if field not in ('panel','round','arm','run'):
                row[field]=float(row[field])
                assert row[field]>=0
        assert 0<row['open4k']<=row['one']<=row['sixteen']<=row['head']<=row['all']
        for cue in ('open4k','one','sixteen','head','all'):
            row['to_'+cue]=row['extract']+row[cue]
    return rows
def stats(rows,a,b):
    def group(id):
        return {(r['run'],r['panel'],r['round']):r for r in rows if r['arm']==str(id)}
    x,y=group(a),group(b)
    assert x and x.keys()==y.keys() and len(x)*2==len(rows)
    print(a,b,'pairs',len(x))
    for field in ['extract','open4k','one','sixteen','head','all','warm','to_open4k','to_sixteen','to_head','to_all','other_open','other_read','other_close']:
        if field not in rows[0]:continue
        first=[x[k][field] for k in x]
        second=[y[k][field] for k in x]
        perc=[100*(1-d/c) for c,d in zip(first,second)]
        print(field,*[round(v,3) for v in [st.median(first),st.median(second),st.median(perc),
            sum(first),sum(second),100*(1-sum(second)/sum(first))]],sum(p>0 for p in perc))
    for panel in sorted(known):
        print(panel,*[round(100*(1-sum(y[k][field] for k in x if k[1]==panel)/sum(x[k][field] for k in x if k[1]==panel)),2) for field in ('extract','to_head','to_all')])
def triple():
    r=load(318)
    assert len(r)==36
    for panel in known:
        here=[x for x in r if x['panel']==panel]
        for pos in range(3):assert {row['arm'] for row in here[pos::3]}=={'169','181','183'}
    for a,b in ((169,181),(169,183),(181,183)):
        stats([x for x in r if int(x['arm']) in (a,b)],a,b)
    for a in ('169','181','183'):
        print('D318',a,*(round(st.median(x[key] for x in r if x['arm']==a),3) for key in
                     ('extract','head','to_head','to_all','other_open','other_read','reopen32')))
    for a,i in ((181,316),(183,317)):
        rr=load(i)+[x for x in r if int(x['arm']) in (169,a)]
        print('combined',i)
        stats(rr,169,a)
def repack():
    assert dict(x.split() for x in (lab/'D320.sha256').read_text().splitlines())==known
    rows=get(lab/'D320.csv')
    assert len(rows)==len(set((r['panel'],r['arm']) for r in rows))==12
    print('identical',sum(int(r['identical']) for r in rows))
    for a in ('169','181','183'):
        xx=[r for r in rows if r['arm']==a]
        assert {r['panel'] for r in xx}==set(known)
        p,q,w=[sum(float(r[k]) for r in xx) for k in ('extract','firstpack','repeatpack')]
        print('repack',a,*[round(x,2) for x in (p,q,w,p+q,q/w)])
if __name__=='__main__':
    for i,candidate in [(316,181),(317,183)]:
        if (lab/f'D{i}.csv').exists():stats(load(i),169,candidate)
    if (lab/'D318.csv').exists():triple()
    if (lab/'D320.csv').exists():repack()
    if (lab/'second.csv').exists():
        rows=get(lab/'second.csv')
        assert len(rows)==8 and all(r['matched']=='7' for r in rows)
        a,b=[[float(r['ms']) for r in rows if int(r['arm'])==arm] for arm in (169,183)]
        print('independent',sum(a),sum(b),100*(1-sum(b)/sum(a)),sum(x>y for x,y in zip(a,b)))
