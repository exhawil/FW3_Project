from pathlib import Path
from statistics import median
from collections import Counter,defaultdict
import csv,sys
path=Path(sys.argv[1])
exp=int(path.stem)
def rows(i):
    with path.with_name(str(i)+'.csv').open(encoding='utf-8-sig') as f:
        return [{k:int(x) for k,x in r.items()} for r in csv.DictReader(f)]
def key(r):return r['set'],r['frame']
ctrl=rows(1543)
audit=rows(1589)
a,b,c,d=[audit[j::4] for j in (0,2,1,3)]
assert len(ctrl)==584 and len(audit)==2336
for q,x,y,z,t in zip(ctrl,a,b,c,d,strict=True):
    assert [v['mode'] for v in (x,y,z,t)]==[0,1,2,3]
    assert (x['bytes'],x['tag'],y['bytes'],y['tag'])==(q['base'],q['tag'],q['trial'],q['newtag'])
    for v in x,y,z,t:
        assert key(v)==key(q) and v['raw']==min(4194304,610000000-v['frame']*4194304)
        assert v['searched']==x['searched'] and v['searched']<=v['raw']
        assert v['route']==(6 if x['route']==6 else x['route']+3*(v['mode']>=2))
        assert (v['route']==6)==(not v['calls'])
    assert x['calls']==y['calls'] and z['calls']==t['calls']
def total(v,k):return sum(r[k] for r in v)
if exp==1589:
    for s in (1,2,3,4,0):
        for route in ([0,1,2,6,None] if s else [None]):
            ids=[i for i,r in enumerate(a) if (not s or r['set']==s) and (route==None or r['route']==route)]
            if not ids:continue
            arms=[[v[i] for i in ids] for v in (a,b,c,d)]
            print(s,route,len(ids),total(arms[0],'searched'),[total(v,'bytes') for v in arms])
            print('standard, Orbit',[[total(v,k) for k in ('matched','commands','cmdbytes')] for v in arms[::2]])
elif exp==1593:
    assert rows(exp)==audit
    print("both match searches and both command coders identical to 1589")
elif exp in (1590,1592):
    data=rows(exp)
    if exp==1592:assert data==rows(1590)
    for v,x,y in zip(data,c,d,strict=True):
        assert key(v)==key(x) and (v['base'],v['tag'])==(x['bytes'],x['tag']) and v['parts']==x['parts']
        assert (v['trial'],v['newtag'])==(y['bytes'],y['tag'])
        if y['tag'] in (224,225):assert v['commands']==x['commands']
        else: assert y['bytes']==x['bytes']
    print('reconstructed',total(data,'identical'),'of',len(data),'differences',[(key(v),v['trial']-v['expected']) for v in data if not v['identical']])
    assert all(v['identical'] and v['trial']==v['expected'] for v in data)
elif exp in (1591,1594):
    raw=Path(sys.argv[2]).read_text(encoding='utf-8-sig').splitlines()
    norm=[];groups=[]
    for line in raw:
        if line.startswith('group,'):groups.append(line.split(',')[1])
        elif line.startswith('layout,'):
            if not norm:norm.append('set,'+line)
            assert 'set,'+line==norm[0]
        else:norm.append(str(len(groups))+','+line)
    assert groups==['01-easy','02-medium']
    if not path.exists():path.write_text('\n'.join(norm)+'\n',encoding='utf-8')
    assert norm==path.read_text(encoding='utf-8').splitlines()
    by=defaultdict(list)
    for row in csv.DictReader(norm):
        s,m,i,t=[int(row[k]) for k in ('set','mode','frame','trial')]
        l=row['layout'];op=row['op'];k=(s-1)*146+i
        r=((a,b,c,d) if exp==1591 else (b,b,d,d))[m][k]
        assert int(row['codec'])==16000+m and int(row['raw'])==r['raw'] and int(row['packed'])==r['bytes']
        assert 0<=int(row['worker'])<20 and int(row['cycles'])>0
        if l=='single':assert int(row['worker'])==int(row['cpu'])==int(row['end_cpu'])==0
        wall,start,stop=map(float,(row['wall'],row['start'],row['stop']))
        assert 0<=float(row['plan'])<=start<=stop<=wall
        by[s,l,t,m,op].append((i,wall,stop-start,a[k]['route']))
    assert list(by)==[(s,l,t,(m+max(t,0))%4,op) for s in [1,2] for l in ['single','parallel'] for t in range(-1,4) for m in [0,1,3,2] for op in 'ed']
    assert all([x[0] for x in v]==list(range(146)) and len({x[1] for x in v})==1 for v in by.values())
    print('restores',sum(len(v) for k,v in by.items() if k[-1]=='d'))
    for s in [1,2]:
        for l in ['single','parallel']:
            for op in 'ed':
                def times(m,route=None):
                    packs=[by[s,l,t,m,op] for t in range(4)]
                    return [v[0][1] if route==None else sum(x[2] for x in v if x[3]==route) for v in packs]
                for route in ([None,s-1,s] if l=='single' else [None]):
                    v=[times(m,route) for m in range(4)]
                    pairs=[(2,0),(3,1),(3,2)] if exp==1591 else [(1,0),(3,2)]
                    print(s,l,op,route,*[round(median(q),3) for q in v],'change',
                          *[round(median([x/y-1 for x,y in zip(v[m],v[n])])*100,2) for m,n in pairs],
                          'wins',*[sum(x<y for x,y in zip(v[m],v[n])) for m,n in pairs])
elif exp==1595:
    data=rows(exp)
    keys=[(r['set'],r['frame'],t,(r['frame']+(6-j if t else j))%7) for r in d for t in range(2 if r['set']<=2 else 1) for j in range(7)]
    assert [(*key(x),x['trial'],x['mode']) for x in data]==keys
    ref={key(r):r for r in d}
    for x in data:
        q=ref[key(x)]
        assert x['packed']==q['bytes'] and x['ns']>0
        assert 0<=x['searched']<=q['searched']
        if not x['mode'] or q['tag'] not in (224,225):assert not x['searched']
    for s in [1,2]:
        for g in [None,s+2,s+3]:
            for m in range(7):
                group=[r for r in data if r['set']==s and r['mode']==m and (g==None or g==ref[key(r)]['route'])]
                assert len(group)>0
                print(s,g,m,total(group,'searched')//2,*[round(total([x for x in group if x['trial']==t],'ns')/1e6,2) for t in (0,1)])
elif exp==1596:
    assert rows(exp)==ctrl
    print('exact private control',len(ctrl),total(ctrl,'trial'))
elif exp==1602:
    data=rows(exp)
    for x,v,t in zip(data,b,d,strict=True):
        assert key(x)==key(v)
        assert x['selected']==int(v['route']==0 and v['tag'] in (224,225))
        ref=t if x['selected'] else v
        assert x['packed']==ref['bytes'] and x['raw']==ref['raw'] and x['tag']==ref['tag']
    print('selected',total(data,'selected'),'packed',total(data,'packed'),'delta',total(data,'packed')-total(b,'bytes'))
elif exp==1608:
    data=rows(exp)
    assert [r['shape'] for r in data]==list(range(6))
    assert all(r['count']==r['corruption']==r['truncated']==44 for r in data)
    assert 0<total(data,'selected')<total(data,'count')
    print('guarded frames',total(data,'count'),'text',total(data,'selected'),'rejected',total(data,'truncated')+total(data,'corruption'))
else:raise ValueError(exp)
