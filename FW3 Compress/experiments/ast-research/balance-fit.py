import csv,sys
from pathlib import Path
from statistics import median,mean
from collections import defaultdict
def load(path,source=None):
    if source:
        infos={}
        with source.open(encoding='utf-8-sig') as f,path.open('w',encoding='ascii',newline='') as out:
            out.write('method,tiles,records,'+next(f))
            for line in f:
                fields=line.rstrip().split(',')
                if fields[0]=='info':infos[fields[1],fields[2]]=','.join(fields[3:])
                else:out.write(infos[fields[0],fields[5]]+','+line)
    def read(p):
        with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
    it=iter(read(path))
    base=read(path.with_name('1776.csv'))
    extra=read(path.with_name('1777.csv'))
    data=[]
    for ix,name in enumerate(('01-easy','02-medium','03-hard','04-random')):
        group=[{} for i in range(146)]
        for width in (1,20):
            for t in range(-1,7):
                for j in range(146):
                    r=next(it)
                    k=146*ix+j
                    b,e=base[k],extra[k]
                    assert (r['layout'],int(r['mode']),int(r['trial']),int(r['frame']))==(name,width,t,j)
                    assert int(r['worker'])<width and int(r['cycles'])>0 and r['op']=='d' and r['codec']=='1765'
                    if width==1:assert r['cpu']==r['end_cpu']=='0'
                    assert all(r[x]==b[x] for x in ('frame','raw','packed'))
                    assert r['method']==b['type'] and int(r['records'])*9==int(b['records'])
                    if r['tag']=='151':assert r['tiles']=='0'
                    else:assert r['tag']=='243' and 0<=int(r['tiles'])<=256
                    a=group[j]
                    if not a:
                        a.update({x:int(r[x]) for x in ('method','tiles','records','raw','packed')})
                        a.update(s=ix+1,i=j,cmd=int(e['commands']),tokens=int(b['opened'])-int(b['pairs']),c1=[],c20=[])
                    assert all(a[x]==int(r[x]) for x in ('method','tiles','records'))
                    if t>=0:a['c'+str(width)].append(int(r['cycles']))
        data.extend(group)
    assert next(it,None) is None
    for r in data:
        r['one']=median(r['c1'])
        r['many']=median(r['c20'])
        n,p=r['raw'],r['packed']
        sparse=r['method']==139
        r.update(old=n/8+(0 if sparse else min(p,n/2)),normal=0 if sparse else n,
              coded=0 if sparse else p,free=n if sparse else 0,mask=r['tiles']*16384)
    return data
def dot(a,b):return sum(x*y for x,y in zip(a,b))
def solve(rows,keys,y):
    cols=[[r[k] for r in rows] for k in keys+[y]]
    a=[[dot(c,d) for d in cols] for c in cols[:-1]]
    for i in range(len(keys)):
        div=a[i][i]
        assert div>0
        a[i]=[v/div for v in a[i]]
        for j in range(len(keys)):
            if i!=j:a[j]=[x-y*a[j][i] for x,y in zip(a[j],a[i])]
    return [r[-1] for r in a]
def scores(rows,y,f):
    errors=[abs(f(r)-r[y]) for r in rows]
    return round(100*sum(errors)/sum(r[y] for r in rows),2)
if __name__=='__main__':
    rows=load(Path(sys.argv[1]),Path(sys.argv[2]) if len(sys.argv)>2 else None)
    for y in ('one','many'):
        for s in range(1,5):
            v=[r[y]/1e6 for r in rows if r['s']==s]
            print(y,s,*[round(f(v),3) for f in (min,median,max)])
        train=[r for r in rows if r['i']<96]
        test=[r for r in rows if r['i']>=96]
        for keys in (['old'],['free','normal','coded'],['free','normal','coded','records','mask'],
                     ['free','normal','coded','records','mask','cmd','tokens']):
            coeff=solve(train,keys,y)
            def predict(r):return dot(coeff,[r[k] for k in keys])
            print(*keys,[round(v,4) for v in coeff],scores(train,y,predict),scores(test,y,predict),
                  [scores([r for r in test if r['s']==s],y,predict) for s in range(1,5)])
