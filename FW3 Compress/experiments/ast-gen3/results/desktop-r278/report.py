from pathlib import Path
import statistics as st
lab=Path(__file__).resolve().parent
original=(lab.parent/'desktop-r260/report.py').read_text()
exec(original[:original.index('known=')]+original[original.index('def engine('):original.index("if __name__")])
def signature(r):
    return tuple(r[k] for k in ('raw','source','bytes','wire'))
def test(i,p,w,n,order):
    s=engine(i,p,w,n,order)
    arch=lab.parent/'desktop-r260/D459'/f'{p}-20.csv'
    if arch.exists():
        ref=read(arch)[0]
        assert all(str(s[0][0][k])==ref[k] for k in ('bytes','wire','source','raw'))
    return s
def combined(groups):
    for key in ('pack','restore'):
        for arm in groups[0]:
            if not arm:continue
            pairs=[(a[key],b[key]) for g in groups for a,b in zip(g[0],g[arm])]
            a=sum(x for x,y in pairs)
            b=sum(y for x,y in pairs)
            print(key,arm,round(a,3),round(b,3),round(100*(1-b/a),3),sum(y<x for x,y in pairs),len(pairs))
if __name__=='__main__':
    base=test(460,'02-medium',20,4,'012345')
    one=test(460,'02-medium',1,4,'012345')
    assert all(signature(base[k][0])==signature(one[k][0]) for k in base)
    names='drivers libraries 01-easy programs managed 02-medium'.split()
    other={p:test(461,p,20,4,'0321') for p in names}
    assert all(signature(base[k][0])==signature(other['02-medium'][k][0]) for k in range(4))
    combined(list(other.values()))
    solo={p:test(462,p,20,8,'10') for p in names+['wow','late']}
    for p in names:
        assert signature(solo[p][1][0])==signature(other[p][3][0])
    combined(list(solo.values()))
    extra='rows ragged mui nls'.split()
    stress={}
    for p in extra:
        a=test(463,p,20,2,'01')
        b=test(463,p,1,2,'01')
        assert all(signature(a[k][0])==signature(b[k][0]) for k in a)
        stress[p]=a
    burst={p:test(464,p,20,6,'054321') for p in ('02-medium','libraries','managed')}
    combined(list(burst.values()))
    last={p:test(465,p,20,8,'01') for p in names+['wow','late']}
    for p in burst:
        assert signature(last[p][1][0])==signature(burst[p][1][0])
    combined(list(last.values()))
    def cross(i,panels,n,order,ref):
        out={}
        for p in panels:
            a=test(i,p,20,n,order)
            b=test(i,p,1,n,order)
            assert all(signature(a[k][0])==signature(b[k][0]) for k in a)
            if p in ref:assert signature(a[0][0])==signature(ref[p][0][0])
            out[p]=a
        return out
    lanes=cross(466,extra,4,'10',stress)
    full='02-medium libraries 01-easy 03-hard 04-random managed wow programs drivers late'.split()
    off={p:test(467,p,20,4,'01') for p in full}
    assert all(signature(g[0][0])==signature(g[1][0]) for g in off.values())
    combined(list(off.values()))
    pix=test(470,'images',20,6,'012345')
    ser=test(471,'images',1,3,'04')
    assert all(signature(ser[k][0])==signature(pix[k][0]) for k in ser)
    maps=cross(472,['images'],4,'0124',{'images':pix})['images']
    assert signature(maps[4][0])==signature(pix[4][0])
    blind=cross(473,['holdout','images'],8,'20',{'images':pix})
    assert signature(blind['images'][2][0])==signature(maps[2][0])
    off2={p:test(474,p,20,4,'02') for p in full+extra}
    assert all(signature(g[0][0])==signature(g[2][0]) for g in off2.values())
    combined(list(off2.values()))
    generated='random32 walk sparse gray sprite audio index'.split()
    synth=cross(475,generated,3,'02',{})
    tested=cross(476,generated+['images','holdout'],5,'10',{**synth,**blind})
    result=cross(477,['middle','holdout','images'],8,'01',tested)
    for p in ('holdout','images'):
        assert signature(result[p][1][0])==signature(tested[p][1][0])
    combined(list(result.values()))
    safety=read(lab/'D478/check.csv')
    assert len(safety)==1 and [int(safety[0][k]) for k in ('total','raw','second','fallback','rejected')]==[64,12,12,40,348]
    general={p:test(479,p,20,6,'10') for p in full+extra}
    assert all(signature(g[0][0])==signature(g[1][0])==signature(off2[p][0][0]) for p,g in general.items())
    for panels in [['02-medium','01-easy','03-hard','04-random'],full,full+extra]:
        print('general',len(panels))
        combined([general[p] for p in panels])
    for p,g in result.items():
        peaks=[]
        for arm in [0,1]:
            group=read(lab/f'D480/{p}-{arm}.csv')
            assert [int(r['trial']) for r in group]==[-1,0,1]
            assert all(int(r['arm'])==arm and int(r['threads'])==20 and all(str(g[arm][0][k])==r[k] for k in ('source','wire','bytes','raw')) for r in group)
            peaks.append(max(int(r['peak']) for r in group))
        print(p,'process peak MiB',*[round(v/(1<<20),2) for v in peaks],round((peaks[1]-peaks[0])/(1<<20),2))
    for w in (1,20):
        measured=[r for p in result for r in read(lab/f'D477/{p}-{w}.csv') if int(r['trial'])>=0]
        for k in ('pack','restore'):
            t=[[float(r[k]) for r in measured if int(r['arm'])==a] for a in (0,1)]
            print(w,k,*[round(sum(v),4) for v in t],round(100*(1-sum(t[1])/sum(t[0])),2),sum(b<a for a,b in zip(*t)))
    print('total bytes',*[sum(g[a][0]['bytes'] for g in result.values()) for a in (0,1)])
    print('resident restores',sum(len(read(p)) for p in lab.glob('D*/*.csv') if p.name!='check.csv'))
