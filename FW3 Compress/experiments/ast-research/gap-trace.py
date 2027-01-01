import csv,sys
from pathlib import Path
from statistics import median,mean
from collections import defaultdict
root=Path(sys.argv[1])
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:yield from csv.DictReader(f)
def rows(i):
    for r in read(i):yield {k:int(v) for k,v in r.items()}
def trace(i):
    frames={(x['set'],x['frame']):x for x in rows(1981) if x['mode']==18}
    batches=defaultdict(list)
    for x in read(i):
        if x['layout']!='parallel' or int(x['trial'])<0:continue
        batches[int(x['set']),int(x['codec']),x['op'],int(x['trial'])].append(x)
    info=defaultdict(list)
    for (s,m,op,t),batch in batches.items():
        last=defaultdict(float)
        wall=float(batch[0]['wall'])
        span=short=long=cycles=0
        for r in batch:
            a,b=map(float,(r['start'],r['stop']))
            assert 0<=a<=b<=wall and float(r['wall'])==wall
            last[r['worker']]=max(last[r['worker']],b)
            span+=b-a
            cycles+=int(r['cycles'])
            if frames[s,int(r['frame'])]['tag'] in (244,139):short+=b-a
            else:long+=b-a
        assert len(batch)==146 and len(last)<=20
        info[s,m,op].append((wall,100*span/(20*wall),max(last.values())-sum(last.values())/20,
                             span/20,short/20,long/20,cycles/1e6))
    print(i,'class arm op wall busy% tail avg sparse other cyclesM')
    for k,group in sorted(info.items()):
        print(*k,*[round(median(x),3) for x in zip(*group)])
def tally():
    frames={(x['mode'],x['frame']):x for x in rows(1981) if x['tag']==244}
    data=list(rows(1986))
    for m in (13,18):
        for th in (2048,4096,8192,16384,32768):
            a=[r for r in data if r['mode']==m and r['threshold']==th]
            assert len(a)==len(set(x['frame'] for x in a))==124
            for x in a:
                f=frames[m,x['frame']]
                assert (x['bytes'],x['packed'],x['records'])==(f['raw'],f['packed'],f['records'])
                assert 0<=x['nt']<=x['budget']<=x['literals']<=x['bytes'] and x['hit']<=x['records']
            print(m,th,*[sum(x[k] for x in a) for k in ('records','literals','gaps','budget','nt','hit','history','detector')],max(x['lag'] for x in a))
if __name__=='__main__':
    tally()
    for i in (1982,*map(int,sys.argv[2:])):trace(i)
