from pathlib import Path
import csv,sys
root=Path(sys.argv[1])
def read(n):
    with (root/f'{n}.csv').open(encoding='utf-8-sig') as f:
        for row in csv.DictReader(f):
            yield {k:int(v) for k,v in row.items()}
def cost(x):
    k=(x|1).bit_length()-1
    r=x-((1<<k) if x else 0)
    return 16*x*k+24*r+((8*r*r)>>k)
def paired():
    screen=(r for r in read(1867) if r['mode']==2)
    for a,b in zip(read(1878),screen,strict=True):
        assert all(a[k]==b[k] for k in ('set','frame','part','n'))
        assert sum(a[k] for k in ('zero','one','two','more'))==a['n']
        yield a,b['bytes']-b['control']
if __name__=='__main__':
    data=list(paired())
    assert len(data)==11467 and cost(0)==cost(1)==0
    for parity in (0,1):
        sub=[(r,d) for r,d in data if r['frame']%2==parity]
        print('parity',parity,'oracle',sum(min(d,0) for r,d in sub))
        for key in ('n','g4','g8','g16','g42'):
            best=[]
            for t in ([1024,2048,3072,4096,5120,6144] if key=='n' else [96,128,160,192,224,256,320,384,448,512]):
                selected=[(r,d) for r,d in sub if r['n']>21845 or r[key]>=t*(1 if key=='n' else 16)]
                gain=[sum(d for r,d in selected if r['set']==s) for s in (1,2)]
                best.append((sum(gain),t,*gain,len(selected)))
            print(key,sorted(best)[:3])
            if key=='g8':print(best)
