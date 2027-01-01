from pathlib import Path
import statistics as st,csv
lab=Path(__file__).resolve().parent
old=lab.parent/'desktop-r298'
def read(p):
    with p.open(newline='') as f:return list(csv.DictReader(f))
def sig(x):return tuple(str(x[k]) for k in ['raw','source','bytes','wire'])
def test(d,p,w,n,order,base=0):
    rows=read(lab/f'D{d}/{p}-{w}.csv')
    assert len(rows)==(n+1)*len(order)
    assert len({(r['raw'],r['source']) for r in rows})==1
    for i,r in enumerate(rows):
        for k in ('threads','arm','trial','raw','bytes','peak','jobs','links','saved','depth'):r[k]=int(r[k])
        for k in ('pack','restore'):r[k]=float(r[k])
        assert r['threads']==w and r['bytes']>0 and r['pack']>0 and r['restore']>0
        t=i//len(order)-1
        assert r['trial']==t and r['arm']==int(order[(i+max(t,0))%len(order)])
    g={}
    for a in sorted(map(int,order)):
        items=[r for r in rows if r['arm']==a]
        assert len({(sig(r),r['jobs'],r['links'],r['saved'],r['depth']) for r in items})==1
        g[a]=items[1:]
    for run in (491,490,492):
        path=old/f'D{run}/{p}-{w}.csv'
        if path.exists():
            ref=next(r for r in read(path) if r['arm']=='1')
            assert sig(g[base][0])==sig(ref)
    print(d,p,w,g[base][0]['bytes'])
    for a,v in g.items():
        m=[]
        for k in ('pack','restore'):
            d=[100*(1-y[k]/x[k]) for x,y in zip(g[base],v)]
            m.extend([round(st.median(r[k] for r in v),3),round(st.median(d),2),sum(x>0 for x in d)])
        print(a,v[0]['jobs'],g[base][0]['bytes']-v[0]['bytes'],*m)
    return g
if __name__=='__main__':
    sweep={p:test(497,p,20,10,'0123456789') for p in ['inf','wide','mof']}
    tiers={p:test(498,p,20,10,'0987654321') for p in ['inf','wide']}
    panels='inf wide mof eng unseen'.split()
    fringes={w:{p:test(499,p,w,6,'012345') for p in panels} for w in (1,20)}
    side={p:test(500,p,20,7,'0123456') for p in panels}
    quick={w:{p:test(501,p,w,6,'054321') for p in panels} for w in (1,20)}
    for w in quick:
        for p,g in quick[w].items():
            assert all(sig(g[a][0])==sig(g[1][0]) for a in (2,3))
            if w==20:assert sig(g[1][0])==sig(side[p][3][0])
    forward={w:{p:test(502,p,w,6,'012345') for p in panels} for w in (1,20)}
    for w in forward:
        for p,g in forward[w].items():
            assert all(sig(g[a][0])==sig(g[1][0]) for a in (2,3,4,5))
    def total(groups,a):
        values=[]
        for k in ['pack','restore']:
            pairs=[(r[k],s[k]) for g in groups for r,s in zip(g[0],g[a])]
            x=sum(u for u,v in pairs)
            y=sum(v for u,v in pairs)
            values.extend([round(x,4),round(y,4),round(100*(1-y/x),3),sum(v<u for u,v in pairs),len(pairs)])
        print('sum',a,*[sum(g[j][0]['bytes'] for g in groups) for j in [0,a]],*values)
    for w in forward:
        for a in range(1,6):total([forward[w][p] for p in panels if p!='wide'],a)
    waves={p:test(503,p,20,8,'01234567') for p in ['inf','wide']}
    for p,g in waves.items():assert sig(g[1][0])==sig(g[2][0])==sig(forward[20][p][3][0])
    more=['inf','mof','eng','kor','unseen']
    fixed={w:{p:test(504,p,w,12,'10') for p in more+['wide']} for w in (1,8,20)}
    for w,g in fixed.items():
        print(w)
        total([g[p] for p in more[:4]],1)
        total([g[p] for p in more],1)
    for p,g in waves.items():assert sig(g[4][0])==sig(fixed[20][p][1][0])
    controls='02-medium 01-easy 03-hard 04-random managed programs libraries drivers wow late ttc fonts admx nls images holdout random32 walk sparse gray sprite audio index longwords'.split()
    suite={p:test(505,p,20,6,'01') for p in controls}
    for p in controls[:-1]:assert sig(suite[p][0][0])==sig(suite[p][1][0])
    total([suite[p] for p in controls[:14]],1)
    total([suite[p] for p in controls[:-1]],1)
    assert list(map(int,read(lab/'D506/check.csv')[0].values()))==[192,77,77,38,3740]
    gate={p:test(507,p,20,5,'01234') for p in ['longwords']+panels}
    for p,g in gate.items():assert sig(g[1][0])==sig(({**fixed[20],**suite})[p][1][0])
    final={w:{p:test(508,p,w,12,'01') for p in more+['wide','longwords']} for w in [1,8,20]}
    for w,g in final.items():
        print('R378',w)
        total([g[p] for p in more[:4]],1)
        for p in g:
            if w==20 and p in gate:assert sig(g[p][1][0])==sig(gate[p][3][0])
            if p=='longwords':assert sig(g[p][1][0])==sig(g[p][0][0])
            elif sig(g[p][1][0])!=sig(fixed[w][p][1][0]):print('altered',w,p)
    books='dickens webster xml reymont'.split()
    expanded={w:{p:test(509,p,w,8,'10') for p in books+['original']} for w in [1,20]}
    for w,g in expanded.items():
        total([g[p] for p in books],1)
        print(w,sum(g[p][0][0]['raw'] for p in books),g['original'][0][0]['raw'])
        assert sig(g['original'][0][0])==sig(g['original'][1][0])
    assert read(lab/'D510/check.csv')==read(lab/'D506/check.csv')
    balanced={p:test(511,p,20,12,'01') for p in ['webster','inf','wide','longwords']}
    even={p:test(512,p,20,12,'01') for p in books+['original']}
    for p,g in even.items():assert sig(g[0][0])==sig(expanded[20][p][0][0])
    assert sig(even['original'][0][0])==sig(even['original'][1][0])
    total([even[p] for p in books],1)
    done={w:{p:test(513,p,w,14,'10') for p in more+['wide','longwords']} for w in [1,8,20]}
    for w,g in done.items():
        print('R380',w)
        total([g[p] for p in more[:4]],1)
        for p in g:
            if sig(g[p][1][0])!=sig(final[w][p][1][0]):print('altered',w,p)
            if p=='longwords':assert sig(g[p][1][0])==sig(g[p][0][0])
    extra={w:[test(514,p,w,8,'01') for p in ('nci','samba','osdb')] for w in (1,20)}
    for w in extra:
        print('fresh expanded',w,sum(g[0][0]['raw'] for g in extra[w]))
        total(extra[w],1)
    common={p:test(515,p,20,4,'10') for p in controls[:-1]}
    for p,g in common.items():assert sig(g[0][0])==sig(g[1][0])
    total([common[p] for p in controls[:14]],1)
    total(list(common.values()),1)
    for w in (20,1):
        for p in ('inf','webster','wide','longwords'):
            g=test(516,p,w,2,'01')
            ref=done[w][p] if p!='webster' else (even[p] if w==20 else expanded[1][p])
            for a in g:assert sig(g[a][0])==sig(ref[a][0])
    def measure(d,groups):
        for p in ['inf','mof','wide','unseen','webster','longwords','02-medium']:
            peaks=[]
            for a in (0,1):
                rows=read(lab/f'D{d}/{p}-{a}.csv')
                assert [int(x['trial']) for x in rows]==[-1,0,1]
                assert all(int(x['threads'])==20 and int(x['arm'])==a and sig(groups[p][a][0])==sig(x) for x in rows)
                peaks.append(max(int(x['peak']) for x in rows)/(1<<20))
            print(p,'peak MiB',*[round(v,2) for v in peaks],round(peaks[1]-peaks[0],2))
    measure(517,{**done[20],**common,**even})
    names='nci samba osdb webster'.split()
    empty={p:test(518,p,20,9,'021') for p in names+panels}
    for p,g in empty.items():
        ref={**done[20],**even,**dict(zip(names,extra[20]))}[p]
        for a in (0,1):assert sig(g[a][0])==sig(ref[a][0])
    for a in [1,2]:
        for group in [names,more[:3]]:total([empty[p] for p in group],a)
    selected={w:{p:test(519,p,w,12,'01') for p in more+['wide','longwords']} for w in [1,8,20]}
    for w,g in selected.items():
        print('R382',w)
        total([g[p] for p in more[:4]],1)
        for p in g:
            if w==20 and p in empty:assert sig(g[p][1][0])==sig(empty[p][2][0])
            if p=='longwords':assert sig(g[p][1][0])==sig(g[p][0][0])
    texts=books+names[:3]
    scaled={w:{p:test(520,p,w,8,'10') for p in texts+['original']} for w in (1,20)}
    for w,g in scaled.items():
        total([g[p] for p in texts],1)
        assert sig(g['original'][0][0])==sig(g['original'][1][0])
        for p in g:
            ref={**expanded[w],**dict(zip(names,extra[w]))}[p]
            assert sig(g[p][0][0])==sig(ref[0][0])
            if w==20 and p in empty:assert sig(g[p][1][0])==sig(empty[p][2][0])
    assert list(map(int,read(lab/'D521/check.csv')[0].values()))==[192,77,77,38,3920,26]
    normal={p:test(522,p,20,4,'01') for p in controls[:-1]}
    for p,g in normal.items():assert sig(g[0][0])==sig(g[1][0])
    total([normal[p] for p in controls[:14]],1)
    total(list(normal.values()),1)
    for w in [1,20]:
        for p in ['inf','wide','webster','osdb','longwords']:
            g=test(523,p,w,2,'10')
            ref={**selected[w],**scaled[w]}[p]
            for a in g:assert sig(g[a][0])==sig(ref[a][0])
    measure(524,{**selected[20],**scaled[20],**normal})
    confirmation={w:{p:test(525,p,w,12,'10') for p in more[:4]} for w in (1,8,20)}
    for w,v in confirmation.items():
        both={}
        for p,g in v.items():
            prev=selected[w][p]
            for a in (0,1):assert sig(g[a][0])==sig(prev[a][0])
            both[p]={a:prev[a]+g[a] for a in (0,1)}
        print('D525',w)
        total(list(v.values()),1)
        print('D519+D525',w,sum(g[0][0]['raw'] for g in both.values()))
        total(list(both.values()),1)
        for p,g in both.items():
            print(p,*[g[a][0]['bytes'] for a in (0,1)],*[round(100*(1-sum(r[k] for r in g[1])/sum(r[k] for r in g[0])),3) for k in ['pack','restore']])
    print('round trips',sum(len(read(p)) for p in lab.glob('D*/*.csv') if p.name!='check.csv'))
    print('selected round trips',sum(len(read(p)) for p in lab.glob('D*/*.csv') if p.name!='check.csv' and int(p.parent.name[1:])>=519))
