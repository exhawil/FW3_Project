import sys,csv
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
def rows(name):
    with path.with_name(str(name)+'.csv').open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
data=rows(path.stem)
it=iter(data)
if path.stem=='1787':
    for b in rows(1776)[:292]:
        for mode in (1781,1782):
            r=next(it)
            assert all(r[k]==b[k] for k in ('set','frame','raw','packed'))
            assert b['type']==r['tag'] and int(r['reader'])==mode and r['valid']=='2'
            assert int(r['rejected'])==int(b['outer'])+12+17+9*(int(b['frame'])%16==0)
    print(len(data),sum(int(r['valid']) for r in data),sum(int(r['rejected']) for r in data))
elif path.stem in ('1788','1809','1823','1841'):
    files=rows('hold'+path.stem)
    assert len(files)>0 and len({r['sha256'] for r in files})==len(files)
    old={r['sha256'] for p in path.parent.glob('hold*.csv') if p.stem[4:].isdigit() and int(p.stem[4:])<int(path.stem) for r in rows(p.stem) if 'sha256' in r}
    assert not old.intersection({r['sha256'] for r in files})
    total=[0]*6
    frames=packed=0
    for i,f in enumerate(files):
        for j,offset in enumerate(range(0,int(f['bytes']),4194304)):
            n=min(4194304,int(f['bytes'])-offset)
            frame=[next(it) for _ in range(21)]
            assert [(int(r['trial']),int(r['mode'])) for r in frame]==[(t,(m+4+i+j+t+1)%3) for t in range(-1,6) for m in range(3)]
            assert all((int(r['file']),int(r['frame']),int(r['raw']))==(i,j,n) for r in frame)
            assert len({(r['packed'],r['tag'],r['votes']) for r in frame})==1
            for m in range(3):
                for k,op in enumerate(('enc','dec')):
                    total[2*m+k]+=median(float(r[op]) for r in frame if int(r['mode'])==m and int(r['trial'])>=0)/1000
            frames+=1
            packed+=int(frame[0]['packed'])
    print(len(files),frames,len(data),sum(int(f['bytes']) for f in files),packed,*[round(v,3) for v in total])
else:raise ValueError(path)
assert next(it,None) is None
