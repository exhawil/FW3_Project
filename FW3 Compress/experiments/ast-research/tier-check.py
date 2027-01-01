from pathlib import Path
import csv,sys
path=Path(sys.argv[1])
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:float(v) if '.' in v else int(v) for k,v in r.items()} for r in csv.DictReader(f)]
exp=int(path.stem)
def ranges(widths):
    at=0;result=[]
    for w in widths:
        assert at%(1<<w)==0
        result.append((at,w));at+=1<<w
    assert at==256
    return result
ctrl=[ranges([0]*16+[1]*4+[2]*2+[3]*2+[4,6,7]),
      ranges([0]*32+[1]*4+[2]*2+[3]*2+[4,4,5,7])]
if exp==1691:
    data=rows(exp)
    section=rows(1667)[::5]
    index={(r['set'],r['half'],r['model'],r['start'],r['width']):r for r in data}
    assert len(index)==len(data)==2*2*3*520
    for s in (1,2):
        for h in (0,1):
            total=sum(r['count'] for r in section if r['set']==s and r['frame']%2==h)
            def uses(m,a,w):return index[s,h,m,a,w]['uses']
            def count(m):
                for w in range(1,9):
                    for a in range(0,256,1<<w):
                        assert uses(m,a,w)==uses(m,a,w-1)+uses(m,a+(1<<(w-1)),w-1)
                return uses(m,0,8)+sum(uses(m,1<<w,w) for w in range(8,17))
            assert total==count(0)==count(1)+count(2)
            assert uses(0,0,0)==count(1)
    def score(s,h,models,t,charge=1):
        def cost(r):return r['rounded']+r['tax']+r['head']*charge
        return sum(cost(index[s,h,m,a,w]) for m in models for a,w in t)
    def best(k,models,train,charge):
        def cost(t):return sum(score(s,h,models,t,charge) for s,h in train)
        def solve(a,w):
            if not w:return {1:[(a,w)]}
            left=solve(a,w-1)
            right=solve(a+(1<<(w-1)),w-1)
            options={} if a<(1 if k else 4) else {1:[(a,w)]}
            low={n:cost(t) for n,t in options.items()}
            l={n:cost(t) for n,t in left.items()}
            r={n:cost(t) for n,t in right.items()}
            for i,x in left.items():
                for j,y in right.items():
                    if i+j<=44 and l[i]+r[j]<low.get(i+j,float('inf')):
                        options[i+j]=x+y;low[i+j]=l[i]+r[j]
            return options
        return min(solve(0,8).values(),key=cost)
    for k,models in [(0,[0]),(1,[1,2]),(1,[1]),(1,[2])]:
        for charge in (0.5,1,2):
            train=[(1,0),(2,0)]
            v=best(k,models,train,charge)
            def gain(s,h):
                return round((score(s,h,models,v)-score(s,h,models,ctrl[k]))/8)
            print(models,charge,len(v)+9,''.join(str(w) for a,w in v),[gain(s,h) for s in (1,2) for h in (0,1)])
elif exp==1693:
    a=rows(exp)
    count=28
    ref=rows(1667)[2::5]
    assert len(a)==len(ref)*count and len(ref)==584
    for j,b in enumerate(ref):
        v=a[j*count:(j+1)*count]
        assert [r['mode'] for r in v]==list(range(count))
        assert v[0]['bytes']==b['bytes']
        for r in v:
            assert all(r[k]==b[k] for k in ('set','frame','parts','count'))
            assert not r['parts'] or min(r['enc'],r['dec'],r['bytes'])>0
    for m in range(count):
        diff=[sum(r['bytes']-b['bytes'] for r,b in zip(a[m::count],ref) if b['set']==s and b['frame']%2==h) for s in (1,2) for h in (0,1)]
        print(m,*diff,sum(diff),*[round(sum(r[k] for r in a[m::count] if r['set']==s)/1e6,2) for s in (1,2) for k in ('enc','dec')])
elif exp in (1694,1695):
    v=rows(1693)
    data=rows(exp)
    if exp==1695:assert data==rows(1694)
    for j,(a,b) in enumerate(zip(rows(1670),data,strict=True)):
        expect=a.copy()
        if a['newtag'] in (232,233):
            expect['newtag']+=2
            delta=v[28*j+10]['bytes']-v[28*j]['bytes']
            expect['expected']+=delta
            expect['trial']+=delta
        assert expect==b and b['identical'],(a,b,expect)
    for s in (1,2,3,4):
        print(s,sum(a['trial'] for a in data if a['set']==s))
elif exp==1702:
    data=rows(exp)
    assert data==rows(1689)
    print(data)
elif exp==1703:
    data=rows(exp)
    old=rows(1690)
    assert len(old)==len(data)==714
    for a,b in zip(old,data,strict=True):
        assert all(a[k]==b[k] for k in ('shape','bytes','capacity'))
        assert 0<=b['written']<=b['capacity']
        if b['capacity']==4718592:assert b['written']>0
    print('frames',len(data),'private',sum(r['tag'] in (234,235) for r in data),'no space',sum(r['written']==0 for r in data))
else:raise ValueError(exp)
