"""Check the complete mixed-literal run against the separate section trials."""
import csv,sys
from pathlib import Path
from statistics import median
root=Path(sys.argv[1])
def read(i):
    with (root/f'{i}.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(v) if k not in ('train','encode','decode') else float(v) for k,v in r.items()} for r in csv.DictReader(f)]
def mapping(test,mode):
    return {(r['set'],r['frame']):r for r in read(test) if r['trial'] in (0,-2) and r['mode'] in ((0,) if r['trial']==-2 else (mode,))}
frames=read(1951)
original=read(1929)
model=mapping(1948,4)
assert len(original)==len(frames)==584
for f,o in zip(frames,original,strict=True):
    assert all(f[k]==o[k] for k in ('set','frame','raw','tag'))
    assert f['control']==o['packed']
    key=f['set'],f['frame']
    private=f['tag'] in (238,239)
    assert f['newtag']==f['tag']+8*private
    assert f['wrongReader']==2*private and f['malformed']=={238:5,239:3}.get(f['tag'],0)
    assert (key in model)==(f['tag']==238)
    d=model.get(key)
    assert f['packed']-f['control']==(d['wire']-d['source'] if d else 0)
print('wrong reader',sum(f['wrongReader'] for f in frames),'bad packets',sum(f['malformed'] for f in frames))
for s in range(1,5):
    a=[f for f in frames if f['set']==s]
    delta=[f['packed']-f['control'] for f in a]
    print('class',s,sum(f['packed'] for f in a),sum(delta),sum(x<0 for x in delta),sum(x>0 for x in delta))
print('total',sum(f['packed'] for f in frames))
r,=read(1952)
assert r['sections']==sum(f['parts'] for f in model.values())
assert r['aliased']==10*r['sections']
assert r['valid']==2*sum(f['mixed'] for f in model.values()) and r['overlap']>0
assert r['truncated']==6*r['valid'] and r['damaged']==7*r['valid']+r['overlap']
print('edges',r)
guard=read(1954)
assert len(guard)==714
for f,g in zip(guard,read(1837),strict=True):
    assert all(f[k]==g[k] for k in ('shape','bytes','capacity'))
    assert 0<=f['written']<=f['capacity']
    if f['capacity']==4718592:assert f['written']
print('refusals',sum(not f['written'] for f in guard))
for r,(w,i) in zip(read(1955),[(w,i) for w in (1,20) for i in (1929,1951)],strict=True):
    assert (r['id'],r['workers'],r['frames'])==(i,w,146)
    assert r['packed']==sum(f['control' if i==1929 else 'packed'] for f in frames if f['set']==2)
    assert r['peak']>=r['prePeak'] and r['maxCharge']>=r['preCharge']
    print('memory MiB',w,i,round(r['peak']/2**20,3),round(r['maxCharge']/2**20,3))
with (root/'hold1949.csv').open(encoding='utf-8-sig') as f:panel=list(csv.DictReader(f))
expected=mapping(1949,4)
data=iter(read(1956))
records=[]
for i,p in enumerate(panel):
    g=expected[3,i]
    a=[next(data) for _ in range(14)]
    for j,r in enumerate(a):
        m=(i+j//2+j%2)%2
        assert (r['file'],r['frame'],r['mode'],r['pass'],r['raw'])==(i,0,m,j//2-1,int(p['bytes']))
        assert all(r[k]>0 for k in ('enc','dec','ec','dc'))
        assert r['packed']==g['packed']+m*(g['wire']-g['source'])
        # Both the 238 and 239 private frames receive new tags.
        assert r['changed']==m
    records.append((p['kind'],[[r for r in a[2:] if r['mode']==m] for m in range(2)]))
assert next(data,None) is None
for kind in ['all']+sorted({k for k,_ in records}):
    files=[a for k,a in records if kind=='all' or k==kind]
    print(kind,len(files),sum(a[0][0]['raw'] for a in files))
    for m in (0,1):
        print(m,sum(a[m][0]['packed'] for a in files),*[round(sum(median(r[k] for r in a[m]) for a in files)/1e6,4) for k in ('enc','dec','ec','dc')])
