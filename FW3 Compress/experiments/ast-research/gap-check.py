from collections import Counter, defaultdict
from statistics import median
from pathlib import Path
import csv,sys
path=Path(sys.argv[1])
def rows(p):
    with p.open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:v if k in ('set','layout','op') else float(v) if '.' in v else int(v) for k,v in r.items()}
ref={('02-medium' if r['layout']=='single' else r['layout'],r['frame']):r
     for r in rows(path.parent/'1244.csv') if r['layout']!='parallel' and r['trial']==-1 and r['op']=='e' and r['codec']==659}
def audit():
    seen=set()
    totals=defaultdict(Counter)
    for r in rows(path):
        key=r['set'],r['frame']
        assert all(r[k]==ref[key][k] for k in ('raw','packed','tag'))
        seen.add(key)
        assert r['misses']<=r['probes'] and r['found']<=r['tested']
        assert r['found']==r['covered']+r['partial']+r['room']
        assert r['good']<=r['partial']+r['room'] and r['bytes']>=6*r['good']
        if r['probes'] or r['tested']:assert (r['tag']==243)==bool(r['route'])
        c={k:x for k,x in r.items() if k not in ('set','frame','raw','tag','packed','route','band','kind')}
        for key in ('band','kind','all'):
            totals[r['set'],r['route'],key,r.get(key,0)].update(c)
    assert seen==set(ref) and len(seen)==584
    print('verified',len(seen))
    for k,c in sorted(totals.items()):
        if k[2]=='all':print(k[0],k[1],*c.values())
        elif k[0]=='02-medium':
            print(*k[1:],c['probes'],c['misses'],c['tested'],c['found'],c['good'],c['bits'],
                round(100*c['good']/max(1,c['tested']),2),round(c['bits']/max(1,c['tested']),3))
if path.stem=='1247':audit()
def factor():
    alt={r['frame']:r for r in rows(path.parent/'1255.csv') if r['layout']=='single'
         and r['mode']==1 and r['trial']==-1 and r['op']=='e' and r['tag']==243}
    data=list(rows(path))
    assert len(alt)==94 and [(r['frame'],r['mode']) for r in data]==[(i,m) for i in alt for m in range(718,726)]
    size={}
    for r in data:
        i=r['frame']
        m=r['mode']-718
        assert r['raw']==alt[i]['raw'] and r['tag']==243
        if m==0:assert r['packed']==ref['02-medium',i]['packed']
        if m==7:assert r['packed']==alt[i]['packed']
        size[i,m]=r['packed']
    total=[sum(size[i,m] for i in alt) for m in range(8)]
    print('verified',len(data),'read write backfill packed delta wins')
    for m,x in enumerate(total):
        print(718+m,m&1,(m>>1)&1,(m>>2)&1,x,x-total[0],sum(size[i,m]<size[i,0] for i in alt))
    for bit in (1,2,4):
        effects=[total[m|bit]-total[m] for m in range(8) if not m&bit]
        print('bit',bit,effects,'mean',sum(effects)/4)
    print('read-write interaction',*(total[j+3]-total[j+2]-total[j+1]+total[j] for j in (0,4)))
if path.stem=='1259':factor()
def screen(first,count):
    ids=[659,654]+list(range(first,first+count))
    frames=[i for i in range(0,146,5) if ref['02-medium',i]['tag']==243]
    seq=defaultdict(list)
    groups=defaultdict(list)
    for r in rows(path):
        i,m=r['frame'],r['mode']
        old=ref['02-medium',i]
        assert r['tag']==old['tag'] and r['raw']==old['raw']
        assert min(r['enc'],r['dec'],r['packed'])>0
        if m in (659,654):assert r['packed']==old['packed']
        seq[i].append((r['trial'],m))
        groups[i,m].append(r)
    assert list(seq)==frames
    for i in frames:
        assert seq[i]==[(t,ids[(j+i//5+3*(t+1))%len(ids)]) for t in range(-1,5) for j in range(len(ids))]
    assert all(len(set(x['packed'] for x in v))==1 for v in groups.values())
    print('verified',len(groups)*6,'id bytes deltaB enc_ms dec_ms enc% dec% wins_enc wins_size')
    for m in ids:
        n=sum(groups[i,m][0]['packed'] for i in frames)
        a,b=([median(x[k] for x in groups[i,m][1:]) for i in frames] for k in ('enc','dec'))
        if m==659:base,old,dec=n,a,b
        print(m,n,n-base,round(sum(a)/1000,3),round(sum(b)/1000,3),round(100*(sum(a)/sum(old)-1),2),
              round(100*(sum(b)/sum(dec)-1),2),sum(x<y for x,y in zip(a,old)),
              sum(groups[i,m][0]['packed']<groups[i,659][0]['packed'] for i in frames))
if path.stem=='1248':screen(670,12)
if path.stem=='1249':screen(682,12)
if path.stem=='1260':screen(726,12)
def long_runs(first=694):
    frames=list(dict.fromkeys((r['set'],r['frame']) for r in rows(path.parent/'1247.csv')
                             if not r['route'] and r['tested']))
    ids=[659,654]+list(range(first,first+12))
    seq=defaultdict(list)
    groups=defaultdict(list)
    for r in rows(path):
        k=r['set'],r['frame']
        m=r['mode']
        assert r['tag']==ref[k]['tag']==151 and r['raw']==ref[k]['raw']
        assert min(r['enc'],r['dec'],r['packed'])>0
        if m in (659,654):assert r['packed']==ref[k]['packed']
        seq[k].append((r['trial'],m))
        groups[k,m].append(r)
    assert list(seq)==frames and len(frames)==94
    for k in frames:
        assert seq[k]==[(t,ids[(j+k[1]+3*(t+1))%14]) for t in range(-1,3) for j in range(14)]
    assert all(len(set(x['packed'] for x in v))==1 for v in groups.values())
    print('verified',len(groups)*4,'id size_change enc_ms dec_ms enc% dec% wins_enc wins_size')
    for name in ('01-easy','02-medium','03-hard','all'):
        keys=[k for k in frames if k[0]==name or name=='all']
        print(name,len(keys))
        for m in ids:
            n=sum(groups[k,m][0]['packed'] for k in keys)
            a,b=([median(x[f] for x in groups[k,m][1:]) for k in keys] for f in ('enc','dec'))
            if m==659:base,old,dec=n,a,b
            print(m,n-base,round(sum(a)/1000,3),round(sum(b)/1000,3),round(100*(sum(a)/sum(old)-1),2),
                  round(100*(sum(b)/sum(dec)-1),2),sum(x<y for x,y in zip(a,old)),
                  sum(groups[k,m][0]['packed']<groups[k,659][0]['packed'] for k in keys))
if path.stem=='1250':long_runs()
if path.stem=='1251':long_runs(706)
if path.stem=='1262':long_runs(738)
if path.stem=='1264':long_runs(750)
def contention(start,source):
    oracle={(r['frame'],r['mode']):r['packed'] for r in rows(path.parent/(source+'.csv'))
            if r['set']=='03-hard' and r['trial']==-1}
    oracle.update({(r['frame'],715):r['packed'] for r in rows(path.parent/'1251.csv')
                   if r['set']=='03-hard' and r['trial']==-1 and r['mode']==715})
    frames=sorted({i for i,m in oracle})
    ids=[659,654,715]+list(range(start,start+12))
    g=defaultdict(list)
    for r in rows(path):
        name,t,m,op=r['layout'],r['trial'],r['mode'],r['op']
        assert r['codec']==ids[m] and r['raw']==4194304 and r['tag']==151
        assert r['packed']==oracle[frames[r['frame']],ids[m]]
        assert r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        if name=='physical':assert r['cpu']==r['end_cpu'] and r['worker']<14
        g[name,t,m,op].append(r)
    assert list(g)==[(name,t,(j+4*(t+1))%15,op) for name in ('auto','physical')
        for t in range(-1,7) for j in range(15) for op in 'ed']
    assert all([r['frame'] for r in v]==list(range(22)) and len(set(r['wall'] for r in v))==1 for v in g.values())
    print('verified',len(g)*11,'peak MiB',round(max(v[0]['peak'] for v in g.values())/2**20,1))
    for name in ('auto','physical'):
        print(name,'id delta bytes enc ms dec ms enc% wins vs 659 / 715 summed ms')
        for m,id in enumerate(ids):
            delta=sum(oracle[i,id]-oracle[i,659] for i in frames)
            a,b=([g[name,t,m,op][0]['wall'] for t in range(7)] for op in 'ed')
            busy=median(sum(r['stop']-r['start'] for r in g[name,t,m,'e']) for t in range(7))
            if not m:base=median(a)
            print(id,delta,round(median(a),3),round(median(b),3),round(100*(median(a)/base-1),2),
                *(sum(a[t]<g[name,t,ctrl,'e'][0]['wall'] for t in range(7)) for ctrl in (0,2)),round(busy,2))
if path.stem=='1263':contention(738,'1262')
if path.stem=='1265':contention(750,'1264')
def regular(id):
    return 694<=id<=717 or 738<=id<=761 or id==1414
def full(id,held=False,hard=False):
    rounds=6 if regular(id) else 0
    n=610000000
    if hard:
        config=dict(auto20=10,cores14=8,fixed20=8,cpu0=4)
    elif held:
        with (path.parent/('hold'+path.stem+'.csv')).open(encoding='utf-8-sig') as f:files=list(csv.DictReader(f))
        n=sum(int(x['bytes']) for x in files)
        assert len(set(x['sha256'] for x in files))==len(files)
        print(len(files),'files',n,'bytes')
        config=dict(auto20=10,cores14=8,fixed20=8,cpu0=4)
    else:
        config=dict(zip(('01-easy','single','parallel','03-hard','04-random'),(rounds,4,10,rounds,rounds)))
    g=defaultdict(list)
    for r in rows(path):
        name,t,m,op=r['layout'],r['trial'],r['mode'],r['op']
        assert r['codec']==(659,id)[m] and r['cycles']>0 and 0<=r['plan']<=r['start']<=r['stop']<=r['wall']
        if name in ('single','cpu0'):assert r['worker']==r['cpu']==r['end_cpu']==0
        if name in ('cores14','fixed20'):assert r['cpu']==r['end_cpu'] and r['worker']<(14 if name=='cores14' else 20)
        g[name,t,m,op].append(r)
    assert list(g)==[(name,t,(j+t+1)%2,op) for name,count in config.items() for t in range(-1,count) for j in range(2) for op in 'ed']
    print('verified',sum(len(v) for k,v in g.items() if k[-1]=='d'),'peak MiB',round(max(v[0]['peak'] for v in g.values())/2**20,2))
    total=[0,0]
    for name,count in config.items():
        size=[]
        for m in (0,1):
            frames=g[name,-1,m,'e']
            assert sum(x['raw'] for x in frames)==n and len(frames)==(n+4194303)//4194304
            size.append(sum(x['packed'] for x in frames))
            if name not in ('parallel','cores14','fixed20','cpu0'):total[m]+=size[-1]
            for i,x in enumerate(frames):
                if held or hard:assert x['packed']==g['auto20',-1,m,'e'][i]['packed']
                if not held and not m:
                    ctrl=ref['03-hard' if hard else '02-medium' if name in ('parallel','single') else name,i]
                    assert all(x[k]==ctrl[k] for k in ('raw','packed','tag'))
                if name=='parallel':assert x['packed']==g['single',-1,m,'e'][i]['packed']
                if x['tag']!=(151 if regular(id) else 243):assert x['packed']==g[name,-1,0,'e'][i]['packed']
            for t in range(-1,count):
                for op in 'ed':
                    v=g[name,t,m,op]
                    assert len(v)==len(frames) and len({x['wall'] for x in v})==1
                    assert all(x['frame']==i and all(x[k]==frames[i][k] for k in ('raw','packed','tag')) for i,x in enumerate(v))
        print(name,*size,size[1]-size[0],sum(x['tag']==243 for x in frames),'normalized')
        if count:
            for op in 'ed':
                a,b=([g[name,t,m,op][0]['wall'] for t in range(count)] for m in (0,1))
                print(op,round(median(a),3),round(median(b),3),round(100*(median(b)/median(a)-1),2),sum(x<y for x,y in zip(b,a)),'/',count)
    print('total',*total,total[1]-total[0])
    if id==757 and not held:
        # The selector must survive a fixed build. Check every frame
        # considered by the screen, including the supposedly unchanged ones.
        prior={(r['set'],r['frame']):r['packed'] for r in rows(path.parent/'1264.csv')
               if r['mode']==id and r['trial']==-1}
        for name in (['auto20'] if hard else ['01-easy','single','03-hard','04-random']):
            group='03-hard' if hard else '02-medium' if name=='single' else name
            a,b=(g[name,-1,m,'e'] for m in range(2))
            differences=[y['packed']-x['packed'] for x,y in zip(a,b)]
            for y in b:
                key=group,y['frame']
                if key in prior:assert y['packed']==prior[key]
            print(group,'smaller',sum(v<0 for v in differences),'larger',sum(v>0 for v in differences))
    if hard:
        active={r['frame'] for r in rows(path.parent/'1247.csv') if r['set']=='03-hard' and r['tested']}
        assert len(active)==22
        print('layout mode median worker ms (selected / others) cycles in millions, tail ms, migrations, final frame selected')
        for name,count in config.items():
            for m in (0,1):
                measurements=[]
                for t in range(count):
                    items=g[name,t,m,'e']
                    last=max(items,key=lambda r:r['stop'])
                    exits=defaultdict(float)
                    for r in items:exits[r['worker']]=max(exits[r['worker']],r['stop'])
                    busy=[sum(r['stop']-r['start'] for r in items if (r['frame'] in active)==inside) for inside in (True,False)]
                    cycles=sum(r['cycles'] for r in items if r['frame'] in active)/1e6
                    measurements.append((*busy,cycles,last['stop']-min(exits.values()),sum(r['cpu']!=r['end_cpu'] for r in items),last['frame'] in active))
                vals=list(zip(*measurements))
                print(name,m,*(round(median(v),3) for v in vals[:-1]),sum(vals[-1]))
    if path.stem=='1252':
        active={r['frame'] for r in rows(path.parent/'1247.csv') if r['set']=='03-hard' and r['tested']}
        assert len(active)==22
        for ids in (active,set(range(146))-active):
            for label in ('cycles','duration','last'):
                def value(m,t):
                    frames=g['03-hard',t,m,'e']
                    if label=='last':return int(max(frames,key=lambda x:x['stop'])['frame'] in ids)
                    return sum((r['cycles']/1e6 if label=='cycles' else r['stop']-r['start']) for r in frames if r['frame'] in ids)
                a,b=([value(m,t) for t in range(6)] for m in (0,1))
                if label=='last':print(len(ids),label,sum(a),sum(b))
                else:print(len(ids),label,round(median(a),2),round(median(b),2),round(100*(median(b)/median(a)-1),2))
def edges(id):
    data=list(rows(path))
    expected=[(c+s,p,m) for c in (4096,32768,65536,131072,262144,1048576,4194304)
              for s in (-17,-8,-1,0,1,8,17) if c+s<=4194304 for p in range(9 if 738<=id<=761 else 7) for m in (659,id)]
    assert [(r['raw'],r['pattern'],r['codec']) for r in data]==expected
    assert {r['tag'] for r in data}=={151,243}
    changed=Counter()
    for x,y in zip(data[::2],data[1::2]):
        assert x['tag']==y['tag']
        if x['packed']!=y['packed']:
            assert x['tag']==(151 if regular(id) else 243)
            changed[x['pattern']]+=1
    assert changed
    if 738<=id<=761:assert changed[7]>0
    print('checked',len(data),'changed lengths by pattern',changed)
if path.stem=='1252':full(715)
if path.stem=='1414':full(1414)
if path.stem=='1253':edges(715)
if path.stem=='1254':full(715,True)
if path.stem=='1255':full(687)
if path.stem=='1256':edges(687)
if path.stem=='1257':full(687,True)
if path.stem=='1261':full(715,hard=True)
if path.stem=='1266':full(757)
if path.stem=='1267':edges(757)
if path.stem=='1268':full(757,True)
if path.stem=='1269':full(757,hard=True)
if path.stem in ('1258','1270'):
    assert list(rows(path))==[dict(vector=v,marker=145*321*10,choices=137*321) for v in (0,1)]
    print('guarded scalar and AVX2 marker and lane selection verified')
def identity():
    output=list(rows(path))
    expected={}
    cpu=defaultdict(list)
    for stage in ('1266','1268'):
        for r in rows(path.parent/(stage+'.csv')):
            name=r['layout']
            if name in ('cpu0','single') and r['op']=='d' and r['trial']>=0:
                group='vsix' if name=='cpu0' else '02-medium'
                cpu[group,r['mode'],r['trial'],r['frame']].append(r['stop']-r['start'])
            if r['trial']!=-1 or r['op']!='e' or name not in ('cpu0','single','01-easy','03-hard','04-random'):continue
            group={'cpu0':'vsix','single':'02-medium'}.get(name,name)
            expected[group,r['frame'],r['mode']]=r
    assert len(output)==637 and len(expected)==1274
    assert len({(r['set'],r['frame']) for r in output})==637
    for r in output:
        a,b=(expected[r['set'],r['frame'],m] for m in (0,1))
        assert r['raw']==a['raw']==b['raw'] and r['tag']==a['tag']==b['tag']
        assert r['packed']==a['packed'] and r['candidate']==b['packed']
        if r['same']:assert r['packed']==r['candidate']
    print('verified',len(output))
    for name in dict.fromkeys(r['set'] for r in output):
        for same in (0,1):
            ids=[r['frame'] for r in output if r['set']==name and r['same']==same]
            if not ids:continue
            print(name,'same',same,len(ids),end=' ')
            if name in ('vsix','02-medium'):
                for m in (0,1):
                    print(round(median(sum(cpu[name,m,t,i][0] for i in ids) for t in range(4)),4),end=' ')
            print()
if path.stem=='1271':identity()
def cross():
    known={(r['set'],r['frame']):r for r in rows(path.parent/'1271.csv')}
    g=defaultdict(list)
    order=('0132','1203','2310','3021')
    peak=0
    for r in rows(path):
        key=r['set'],r['frame']
        m=r['arm']
        x=known[key]
        assert r['raw']==x['raw'] and r['same']==x['same'] and r['packed']==x['candidate' if m&2 else 'packed']
        assert min(r['ms'],r['cycles'])>0
        peak=max(peak,r['peak'])
        g[r['set'],r['trial'],m].append(r)
    names=('02-medium','03-hard')
    assert list(g)==[(name,t,int(m)) for name in names for t in range(-1,8)
                    for m in ('0123' if t<0 else order[min(t,7-t)])]
    assert all([x['frame'] for x in v]==list(range(146)) for v in g.values())
    print('verified',sum(map(len,g.values())),'peak',round(peak/2**20,2))
    for name in names:
        for same in ((1,) if name==names[0] else (1,0)):
            print(name,'same',same)
            for field in ('ms','cycles'):
                a=[[sum(r[field] for r in g[name,t,m] if r['same']==same) for t in range(8)] for m in range(4)]
                print(field,*(round(median(v)/(1e6 if field=='cycles' else 1),4) for v in a))
                for key,pairs in [('reader',((0,1),(2,3))),('input',((0,2),(1,3)))]:
                    ratios=[a[y][t]/a[x][t] for x,y in pairs for t in range(8)]
                    print(key,round(100*(median(ratios)-1),2),sum(v<1 for v in ratios),'/16')
if path.stem=='1272':cross()
