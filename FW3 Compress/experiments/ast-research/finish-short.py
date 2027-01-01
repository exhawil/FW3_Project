import sys,csv
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
if len(sys.argv)>2:
    with Path(sys.argv[2]).open(encoding='utf-8-sig') as source,path.open('w',encoding='ascii',newline='') as dest:
        dest.write('sparse,active,'+next(source))
        for line in source:
            if line.startswith('decision,'):
                _,name,n,sparse,active=line.strip().split(',')
                assert int(n)==int(name.split('-')[0])
            else:
                assert line.startswith(name+',')
                dest.write(sparse+','+active+','+line)
sets={True:[],False:[]}
with path.open(encoding='ascii') as f:
    it=csv.DictReader(f)
    print('layout sparse active fifo weighted stable auto deltas vs fifo and wins')
    for n in (23,39,57,77,89,120):
        for mix in ('012','123','0123','01'):
            name=f'{n}-{mix}'
            base=None
            times=[[] for _ in range(4)]
            for t in range(-1,12):
                for j in range(4):
                    m=(max(0,t)+(0,1,3,2)[j])%4
                    group=[next(it) for i in range(n)]
                    r=group[0]
                    sparse=int(r['sparse'])
                    use=10<=sparse<=n-10 and 20<n<=80
                    key=[]
                    for i,a in enumerate(group):
                        assert (a['layout'],int(a['trial']),int(a['mode']),int(a['frame']))==(name,t,m,i)
                        assert a['op']=='d' and int(a['codec'])==1765 and int(a['raw'])==4194304
                        assert int(a['sparse'])==sparse and int(a['active'])==int(use)
                        assert 0<=int(a['worker'])<20 and int(a['cycles'])>0
                        assert a['wall']==r['wall'] and 0<=float(a['plan'])<=float(a['start'])<float(a['stop'])<=float(a['wall'])
                        key.append((a['packed'],a['tag'],sparse,use))
                    if base is None:base=key
                    assert key==base
                    if t>=0:times[m].append(float(r['wall']))
            stats=[]
            for v in times[1:]:
                d=[100*(b/a-1) for a,b in zip(times[0],v)]
                stats.append((round(median(d),2),sum(x<0 for x in d)))
            print(name,sparse,int(use),*[round(median(v),3) for v in times],*stats)
            sets[use].append(times)
    assert next(it,None) is None
for use,groups in [*sets.items(),('all',sets[True]+sets[False])]:
    sums=[[sum(g[m][t] for g in groups) for t in range(12)] for m in range(4)]
    print('active',use,'layouts',len(groups),'median sums',*[round(median(v),3) for v in sums])
    for v in sums[1:]:
        d=[100*(b/a-1) for a,b in zip(sums[0],v)]
        print(round(median(d),3),sum(x<0 for x in d),[round(x,2) for x in d])
