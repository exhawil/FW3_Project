from pathlib import Path
from collections import defaultdict
from statistics import median
import sys,csv
path=Path(sys.argv[1])
def rows(p):
    with p.open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:(v if k in ('layout','op','group') else float(v) if '.' in v else int(v)) for k,v in r.items()}
ref={(r['frame'],r['codec']):r for r in rows(path.parent/'1237.csv') if r['layout']=='single' and r['trial']==-1 and r['op']=='e'}
def parts():
    g=defaultdict(list)
    for r in rows(path):
        k=r['frame'],r['codec']
        assert all(r[key]==ref[k][key] for key in ('raw','packed','tag'))
        assert r['entropy']>=r['codes']+r['stream']+r['literal'] and r['parse']>0 and not r['unused']
        g[k].append(r)
    assert set(g)=={k for k in ref if k[1]!=654}
    assert all([r['trial'] for r in v]==list(range(-1,4)) for v in g.values())
    cols='wall parse entropy literal stream codes init hash select filter'.split()
    print('verified',len(g)*5,*cols)
    for tag in (151,243,0):
        for c in (573,659):
            vals=[v[1:] for k,v in g.items() if k[1]==c and (not tag or v[0]['tag']==tag)]
            print(tag,c,len(vals),*(round(sum(median(r[x] for r in v) for v in vals)/1000,3) for x in cols))
if path.stem=='1239':parts()
def screen(count):
    g=defaultdict(list)
    for r in rows(path):
        i=r['frame']
        assert all(r[k]==ref[i,659][k] for k in ('packed','tag','raw')) and r['wall']>0
        g[i].append(r)
    assert list(g)==list(range(0,146,5))
    times={}
    for i,v in g.items():
        cycle=['012','120','201','021','210','102']
        assert [(r['trial'],r['mode']) for r in v]==[(t,int(cycle[(i//5+t+1)%6][j]) if count==3 else (j+i//5+3*(t+1))%count)
            for t in range(-1,6) for j in range(count)]
        for m in range(count):
            times[i,m]=median(r['wall'] for r in v if r['trial']>=0 and r['mode']==m)
    print('verified',sum(map(len,g.values())))
    for tag in (151,243,0):
        ids=[i for i in g if not tag or ref[i,659]['tag']==tag]
        print(tag,len(ids),'mode sum_ms delta% wins vs archived / rebuilt')
        for m in range(count):
            total=sum(times[i,m] for i in ids)
            if m==0:base=total
            print(m,round(total/1000,3),round(100*(total/base-1),2),*(sum(times[i,m]<times[i,j] for i in ids) for j in (0,1)))
if path.stem in ('1240','1241','1243'):screen(10)
if int(path.stem)>=1242:
    from runpy import run_path
    tests=run_path(str(Path(__file__).with_name('decode-check.py')))
    if path.stem=='1242':tests['full'](False,660,659)
    if path.stem=='1244':tests['full'](False,665,659)
    if path.stem=='1245':tests['edges']()
    if path.stem=='1246':screen(3)
    if path.stem in ('1242','1244'):
        totals=defaultdict(list)
        for r in rows(path):
            if r['layout']=='single' and r['trial']>=0 and r['op']=='e':
                totals[r['frame'],r['mode']].append(r['stop']-r['start'])
        for subset in (0,1):
            ids=[i for i in range(146) if bool(i%5)==bool(subset)]
            a,b=([median(totals[i,m]) for i in ids] for m in (0,1))
            print('streamed',len(ids),round(sum(a),3),round(sum(b),3),
                  round(100*(sum(b)/sum(a)-1),2),sum(x<y for x,y in zip(b,a)))
