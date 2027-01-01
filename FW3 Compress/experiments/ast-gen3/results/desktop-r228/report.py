from pathlib import Path
import csv,statistics as st,sys
root=Path(__file__).resolve().parent
def rows(run):
    out={}
    for path in sorted((root/f'D{run}').glob('*.csv')):
        with open(path,newline='') as f: data=list(csv.DictReader(f))
        assert data and all(float(x['pack'])>0 and float(x['restore'])>0 for x in data)
        assert len({x['source'] for x in data})==1
        for arm in sorted(set(x['arm'] for x in data)):
            a=[x for x in data if x['arm']==arm]
            assert [int(x['trial']) for x in a]==list(range(-1,len(a)-1))
            assert len({(x['bytes'],x['wire']) for x in a})==1
            out[path.stem,arm]=a[1:]
    assert out
    return out
def med(a,k):return st.median(float(x[k]) for x in a)
def profile():
    base=rows(377)
    for (panel,arm),a in rows(378).items():
        b=base[panel,arm]
        assert [(x['source'],x['wire']) for x in a]==[(x['source'],x['wire']) for x in b]
        total=sum(med(a,'ms'+str(j)) for j in (42,74,77))
        print(panel,'pack,restore',*[round(med(b,k),2) for k in ('pack','restore')],'route sum',round(total,2),'match cmd compact %',*[round(med(a,k)*1e-4/total,2) for k in ('match','cmd','compact')])
def paired(*runs):
    agg={}
    for run in runs:
        data=rows(run)
        for key,values in data.items():
            agg.setdefault(key,[]).extend(values)
    for (panel,arm),a in sorted(agg.items()):
        b=agg[panel,'0']
        assert len(a)==len(b) and len({x['source'] for x in a+b})==1 and len({x['wire'] for x in a})==1
        if (panel,'0') in rows(377):assert b[0]['wire']==rows(377)[panel,'0'][0]['wire']
        def change(k):
            p=[100*(1-float(s[k])/float(t[k])) for s,t in zip(a,b)]
            return round(st.median(p),2),sum(x>0 for x in p)
        print(panel,arm,len(a),int(b[0]['bytes'])-int(a[0]['bytes']),round(med(a,'pack'),2),*change('pack'),*change('restore'))
def audit():
    baseline=rows(377)
    std=['01-easy','02-medium','03-hard','04-random']
    others=['drivers','libraries','managed','programs']
    def both(names):return [f'{n}-{w}' for n in names for w in [1,20]]
    def wide(names):return [f'{n}-20' for n in names]
    config={
        377:(both(std),'0',2),378:(both(std[:3]),'0',2),
        379:(both(std[1:2]),'012345',3),380:(both(std[1:2]),'20',6),
        381:(both(std[1:2]),'01',6),382:(both(['drivers','managed']),'10',4),
        383:(both(std[1:2]),'012345',3),384:(wide(std),'0234',4),
        385:(wide(others),'10',6),386:(wide(std),'01',8),
        387:(wide(others+std),'10',6),389:(wide(std[2:]),'01',10)}
    checked=0
    for run,(panels,arms,rounds) in config.items():
        results=rows(run)
        assert set(results)=={(p,a) for p in panels for a in arms}
        for p in panels:
            order='01' if run==387 and p in wide(others) else arms
            with open(root/f'D{run}/{p}.csv') as f: seq=list(csv.DictReader(f))
            for i in range(-1,rounds):
                j=max(i,0)%len(order)
                assert ''.join(x['arm'] for x in seq if int(x['trial'])==i)==order[j:]+order[:j]
            for a in arms:
                v=results[p,a]
                checked+=len(v)
                assert len(v)==rounds and all(x['threads']==p.split('-')[-1] for x in v)
                if run not in (379,383) or a=='0' or (run==379 and a in '12'):
                    ref=baseline.get((p,'0'),results[p,'0'])[0]
                    assert all(all(x[k]==ref[k] for k in ['source','wire','bytes','raw']) for x in v)
                if run in (387,389):
                    depth=dict(zip(wide(std+others),[4,4,2,0,0,4,4,3]))[p] if a=='1' else 0
                    assert all(int(x['depth'])==depth for x in v)
    for p in std:
        peak=[]
        for a in '01':
            with open(root/f'D388/{p}-{a}.csv') as f: data=list(csv.DictReader(f))
            ref=baseline[p+'-20','0'][0]
            assert [x['trial'] for x in data]==['-1','0','1']
            assert all(x['arm']==a and x['wire']==ref['wire'] and x['source']==ref['source'] for x in data)
            checked+=2
            peak.append(max(int(x['peak']) for x in data)/2**20)
        print(p,'MiB',*[round(t,2) for t in peak+[peak[1]-peak[0]]])
    with open(root/'D388/checks.csv') as f: cases=list(csv.DictReader(f))
    sizes=[167772159,167772160,167772161,251658241,335675391]
    assert len(cases)==20 and {(int(x['width']),int(x['bytes'])) for x in cases}=={(w,n) for w in (7,8,20,32) for n in sizes}
    for x in cases:
        assert int(x['reused']) and x['exact']==x['smallReject']==x['damageReject']=='1'
        assert int(x['depth'])==(0 if x['width']=='7' else [0,2,3,4,4][sizes.index(int(x['bytes']))])
    print('measured rows',checked,'boundary cases',len(cases))
    paired(387,389)

if __name__=='__main__':
    if len(sys.argv)>1:paired(*map(int,sys.argv[1:]))
    else:profile();audit()
