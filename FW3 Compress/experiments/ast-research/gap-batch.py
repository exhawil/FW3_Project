from pathlib import Path
import sys,csv
from statistics import median
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:yield from csv.DictReader(f)
def rows(i):
    for r in read(i):yield {k:int(v) for k,v in r.items()}
# External slot boundaries stay unchanged. Discard no rounds.
def verify(i,policy,first,layouts,arms,rounds,ops='ed'):
    target=root/f'{i}.csv'
    packages=i in (1991,1992,2017,2018)
    s={2009:1,2010:2,2011:4,2012:4,2015:2,2016:1}.get(i,5 if packages else 3)
    if len(sys.argv)>2:
        path=Path(sys.argv[2])
        with path.open(encoding='utf-8-sig') as f:
            assert next(f).strip()=='group,0'+str(s)+'-'+('','easy','medium','hard','random','packages')[s]
            header=next(f)
            assert header.startswith('layout,')
            with target.open('w',encoding='ascii') as out:
                out.write('set,'+header)
                for line in f:out.write(str(s)+','+line)
    frames=[r for r in rows(1981) if r['mode']==policy and r['set']==(3 if packages else s)]
    assert len(frames)==146 and sum(r['raw'] for r in frames)==610000000
    if packages:
        panel=list(read('hold1991'))
        seen={r['sha256'].lower() for p in root.glob('hold*.csv') if int(p.stem[4:])<1991 for r in read(p.stem) if r.get('sha256')}
        frames=[]
        for r in panel:
            h=r['sha256'].lower()
            assert h not in seen
            seen.add(h)
            n=int(r['bytes'])
            assert 4*2**20<=n<=40*2**20
            while n:
                take=min(n,4*2**20)
                frames.append(dict(frame=len(frames),raw=take))
                n-=take
        print('files',len(panel),'frames',len(frames),'raw',sum(x['raw'] for x in frames))
    it=iter(read(i))
    perms=((0,1,3,2),(1,2,0,3),(2,3,1,0),(3,0,2,1))
    total=0
    for label,w in layouts:
        stats={}
        for t in range(-1,rounds):
            order=perms[0 if t<0 else t%8 if t%8<4 else 7-t%8] if arms==4 else (0,1) if t<=0 or not t%2 else (1,0)
            for m in order:
                for op in ops:
                    batch=[next(it) for _ in frames]
                    assert len({r['wall'] for r in batch})==1
                    for f,r in zip(frames,batch):
                        codec=first+m if arms==4 else (1981,1989)[m]
                        assert (int(r['set']),r['layout'],int(r['trial']),int(r['mode']),int(r['codec']),r['op'])==(s,label,t,m,codec,op)
                        if packages:
                            for k in ('packed','tag'):assert f.setdefault(k,int(r[k]))==int(r[k])
                        assert all(int(r[k])==f[k] for k in ('frame','raw','packed'))
                        assert 0<=int(r['worker'])<w and 0<=float(r['start'])<=float(r['stop'])<=float(r['wall']) and int(r['cycles'])>0
                        if w==1:assert r['cpu']==r['end_cpu']=='0'
                    stats[t,m,op]=float(batch[0]['wall']),sum(int(r['cycles']) for r in batch)/1e6
                    if op=='d':total+=len(batch)
        for op in ops:
            for j,unit in enumerate(('ms','Mcycles')):
                a=[[stats[t,m,op][j] for t in range(rounds)] for m in range(arms)]
                print(label,op,unit,'medians',*[round(median(v),4) for v in a])
                for m,v in enumerate(a[1:],1):
                    d=[100*(b/x-1) for b,x in zip(v,a[0])]
                    print(label,op,unit,m,round(median(d),3),sum(k<0 for k in d),round(min(d),2),round(max(d),2))
    assert next(it,None) is None
    print('restores',total)
    if packages:
        print('packed',sum(x['packed'] for x in frames),'sparse',sum(x['tag']==244 for x in frames),sum(x['raw'] for x in frames if x['tag']==244))
layout=(('single',1),('parallel',20))
run=int(sys.argv[1])
root=Path(__file__).resolve().parent/'results'
if run==1987:verify(run,18,198700,layout,4,8)
elif run==1988:verify(run,13,198710,layout,4,8)
elif run in (1989,1990,1991,1992,2009,2010,2011):verify(run,13 if run in (1990,1992) else 18,1981,layout,2,8)
elif run==1996:verify(run,18,199600,layout,4,8)
elif run==1997:verify(run,13,199610,layout,4,8)
elif run==1998:verify(run,18,1981,[(f'w{w}',w) for w in (1,2,4,8,12,16,20)],2,6,'d')
elif 2012<=run<=2018:verify(run,13 if run in (2014,2018) else 18,1981,layout,2,8)
else:raise ValueError(run)
