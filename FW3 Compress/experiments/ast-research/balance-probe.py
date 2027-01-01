from pathlib import Path
from statistics import median
import sys,csv,runpy
env=runpy.run_path(str(Path(__file__).with_name('balance-fit.py')))
path=Path(sys.argv[1])
rows=env['load'](path.with_name('1792.csv'))
with path.open(encoding='ascii') as f:
    it=csv.DictReader(f)
    times={}
    for a in rows:
        for t in range(5):
            for j in (0,1):
                m=(t+j+a['i'])%2
                r=next(it)
                assert (a['i'],a['s'],m,t)==tuple(int(r[k]) for k in ('frame','set','mode','pass'))
                assert all(a[k]==int(r[k]) for k in ('raw','packed','method','records','tiles','tokens'))
                if m:assert int(r['cmd'])==a['cmd']
                elif not t:a['guess']=int(r['cmd'])
                else:assert a['guess']==int(r['cmd'])
                key=(m,t,a['s'])
                times[key]=times.get(key,0)+float(r['ms'])
    assert next(it,None) is None
for m in (0,1):
    print(m,'warm ms',*[round(median(times[m,t,s] for t in range(1,5)),4) for s in range(1,5)])
for y in ('one','many'):
    tr=[a for a in rows if a['i']<96]
    te=[a for a in rows if a['i']>=96]
    for k in ('guess','cmd'):
        keys=['raw','normal','records','mask',k,'tokens']
        coef=env['solve'](tr,keys,y)
        score=env['scores'](te,y,lambda a:env['dot'](coef,[a[x] for x in keys]))
        print(y,k,[round(x,3) for x in coef],score)
    for k in ('guess','cmd'):
        def predict(a):
            if y=='one':return (a['raw']+a['normal'])*3/16+a['records']*144+a['mask']/2+21*a[k]+2.5*a['tokens']
            return a['raw']*2.5+a['records']*640+a['mask']*1.5+16*a[k]+4.5*a['tokens']
        print('fixed',y,k,env['scores'](te,y,predict),[env['scores']([a for a in te if a['s']==s],y,predict) for s in range(1,5)])
