from pathlib import Path
from collections import Counter,defaultdict
from statistics import median
import csv,sys
p=Path(sys.argv[1])
exp=int(p.stem)
def rows(id):
    with (p.parent/f'{id}.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            yield {k:float(v) if '.' in v else int(v) for k,v in r.items()}
def key(r):return r['set'],r['frame']
prior={key(r):r for r in rows(1511)}
queue_ids={1529:(1489,1521,1528),1537:(1489,1528,1536),
           1544:(1489,1528,1543),1554:(1489,1543,1553),1563:(1489,1553,1562),
           1574:(1489,1543,1573),1582:(1489,1543,1581),1597:(1489,1543,1596),
           1603:(1543,1596,1602),1615:(1489,1596,1614),1626:(1489,1614,1625),
           1636:(1614,1625,1635),1646:(1635,1644,1645),1658:(1635,1655,1656),
           1671:(1635,1669,1670),1683:(1670,1681,1682),1696:(1682,1694,1695),
           1711:(1694,1709,1710)}
panels={1524:1524,1532:1524,1540:1524,1547:1524,1548:1548,1557:1524,1558:1558,
        1566:1524,1567:1567,1577:1524,1578:1578,1585:1524,1586:1586,
        1600:1524,1601:1601,1606:1601,1607:1607,1618:1524,1619:1619,1620:1607,
        1629:1524,1630:1630,1631:1607,1639:1524,1640:1640,1641:1607,
        1649:1524,1650:1650,1651:1607,1661:1524,1662:1662,1663:1607,
        1674:1524,1675:1662,1676:1607,1686:1524,1687:1662,1688:1607,
        1699:1524,1700:1700,1701:1607,1714:1524,1715:1700,1716:1607,1717:1717}
info={key(r):r for r in rows(1502)}
assert list(info)==list(prior) and len(info)==584
def total(v):
    a=Counter()
    for r in v:a.update(r)
    return a
if exp in (1515,1516,1517):
    data=list(rows(exp))
    modes=10 if exp==1515 else 12
    assert [(key(r),r['mode']) for r in data]==[(k,m) for k in prior for m in range(modes)]
    if exp==1517:
        for r,q in zip(data,rows(1516)):
            assert all(r[k]==q[k] for k in ('bytes','mode','frame','set'))
    for j,r in enumerate(data):
        k=key(r);b=prior[k]
        assert all(info[k][v]==r[v] for v in ('parts','count','seq'))
        if r['mode']<=1:assert b['base']+r['bytes']-r['seq']==b['alt']
        if exp==1515:
            if r['mode']==3:assert r['bytes']==data[j-1]['bytes']
        else:
            group=(0,0,0,0,4,4,6,6,6,9,10,10)[r['mode']]
            assert r['bytes']==data[j-r['mode']+group]['bytes']
    for s in (1,2,3):
        for m in range(modes):
            a=total(r for r in data if r['set']==s and r['mode']==m)
            print(s,m,a['bytes']-a['seq'],round(a['encode']/1000,2),round(a['decode']/1000,2))
elif exp in (1518,1521):
    data=list(rows(exp));ref={key(r):r for r in rows(1517) if r['mode']==4}
    assert list(map(key,data))==list(prior)
    for r in data:
        k=key(r);a=prior[k];b=ref[k]
        assert (a['base'],a['tag'],a['parts'])==(r['base'],r['tag'],r['parts'])
        if k[0]<=2:
            assert r['expected']==a['base']+b['bytes']-b['seq'] and r['commands']==b['count']
            assert r['newtag']==(224 if a['tag']==218 else 225)
        else:assert r['trial']==a['base']==r['expected'] and r['identical']==1
    for s in (1,2,3,4,0):
        a=total(r for r in data if s==0 or r['set']==s)
        print(s,a['base'],a['trial'],a['trial']-a['base'],a['trial']-a['expected'],a['identical'])
    if exp==1521:assert all(r['identical'] for r in data)
elif exp==1520:
    ref={key(r):r for r in rows(1518) if not r['identical']}
    by=defaultdict(list)
    for r in rows(exp):
        by[key(r)].append(r)
    assert set(by)==set(ref)
    for k,v in by.items():
        assert v[-1]['part']==65535 and v[-1]['same']
        assert [r['part'] for r in v[:-1]]==list(range(len(v)-1))
        assert sum(r['trialbytes']-r['refbytes'] for r in v)==ref[k]['trial']-ref[k]['expected']
        print(k,Counter((r['refkind'],r['trialkind'],r['refbytes'],r['trialbytes']) for r in v if not r['same']))
elif exp in (1519,1522) or exp in queue_ids:
    source=Path(sys.argv[2])
    raw=source.read_text(encoding='utf-8-sig').splitlines()
    normalized=[]
    groups=[]
    for row in raw:
        if row.startswith('group,'):
            groups.append(row.split(',')[1])
        elif row.startswith('layout,'):
            if not normalized:normalized.append('set,'+row)
            assert normalized[0]=='set,'+row
        else:normalized.append(str(len(groups))+','+row)
    assert groups==['01-easy','02-medium','03-hard','04-random'][:4 if exp==1519 else 2]
    if not p.exists():p.write_text('\n'.join(normalized)+'\n',encoding='utf-8')
    assert p.read_text(encoding='utf-8').splitlines()==normalized
    ctrl={}
    with (p.parent/'1489.csv').open(encoding='utf-8-sig') as f:
        for r in csv.DictReader(f):
            if r['trial']=='-1' and r['layout']=='single' and r['op']=='e' and r['mode']=='0':
                ctrl[int(r['set']),int(r['frame'])]=int(r['packed'])
    trial={key(r):r for r in rows(1518)}
    if exp!=1519:final={key(r):r for r in rows(1521)}
    if exp in (1563,1574,1582):peak={key(r):r for r in rows(exp-1)}
    if exp==1603:hybrid={key(r):r for r in rows(1602)}
    if exp in (1671,1683):fold={key(r):r for r in rows(1670)}
    if exp in (1696,1711):tier=[{key(r):r for r in rows(k)} for k in queue_ids[exp]]
    by=defaultdict(list)
    with p.open(encoding='utf-8') as f:
        for r in csv.DictReader(f):
            k=int(r['set']),int(r['frame']);m=int(r['mode']);t=int(r['trial']);l=r['layout']
            if exp==1519:
                assert int(r['codec'])==(659,1489,1518)[m]
                assert int(r['packed'])==(ctrl[k],trial[k]['base'],trial[k]['trial'])[m]
            elif exp in queue_ids:
                assert int(r['codec'])==queue_ids[exp][m]
                expected=peak[k]['trial'] if exp in (1563,1574,1582) and m==2 else final[k]['trial' if m else 'base']
                if exp==1603:expected=hybrid[k]['packed'] if m==2 else final[k]['trial']
                if exp in (1636,1646,1658):expected=final[k]['trial']
                if exp==1671:expected=(fold if m else final)[k]['trial']
                if exp==1683:expected=fold[k]['trial']
                if exp in (1696,1711):expected=tier[m][k]['trial']
                assert int(r['packed'])==expected
            else:
                assert int(r['codec'])==(1489,1518,1521)[m]
                assert int(r['packed'])==(trial[k]['base'],trial[k]['trial'],final[k]['trial'])[m]
            assert int(r['raw'])==prior[k]['raw'] and int(r['cycles'])>0
            assert 0<=int(r['worker'])<20
            if l=='single':assert int(r['cpu'])==int(r['end_cpu'])==int(r['worker'])==0
            assert 0<=float(r['plan'])<=float(r['start'])<=float(r['stop'])<=float(r['wall'])
            by[k[0],l,t,m,r['op']].append((k[1],float(r['wall'])))
    cfg={'single':3,'parallel':6}
    assert list(by)==[(s,l,t,(j+max(t,0))%3,op) for s in range(1,1+len(groups)) for l,c in cfg.items() for t in range(-1,c) for j in range(3) for op in 'ed']
    for v in by.values():
        assert [x for x,y in v]==list(range(146)) and len({y for x,y in v})==1
    print('restores',sum(len(v) for k,v in by.items() if k[-1]=='d'))
    for s in range(1,1+len(groups)):
        for l,c in cfg.items():
            for op in 'ed':
                times=[[by[s,l,t,m,op][0][1] for t in range(c)] for m in range(3)]
                d=[a/b-1 for a,b in zip(times[2],times[1])]
                print(s,l,op,*[round(median(v),3) for v in times],round(median(d)*100,2),sum(x<0 for x in d))
                if exp!=1519:
                    d=[a/b-1 for a,b in zip(times[2],times[0])]
                    first=queue_ids[exp][0] if exp in queue_ids else 1489
                    print('vs',first,round(median(d)*100,2),sum(x<0 for x in d))
                    if exp in (1646,1658,1671,1683,1696,1711):
                        d=[a/b-1 for a,b in zip(times[1],times[0],strict=True)]
                        print(queue_ids[exp][1],'vs',first,round(median(d)*100,2),sum(x<0 for x in d))
elif exp==1523 or exp-1 in queue_ids:
    data=list(rows(exp))
    ids=(1489,1518,1521) if exp==1523 else queue_ids[exp-1]
    assert [(r['id'],r['workers']) for r in data]==[(m,w) for w in (1,20) for m in ids]
    for r in data:
        assert r['frames']==146
        assert r['packed']=={1489:231380889,1518:230656367,1562:230616910,1573:230426058,
                            1581:230585317,1669:230540768,1670:230540768,
                            1681:230540768,1682:230540768,
                            1694:230451444,1695:230451444,
                            1709:230312139,1710:230312139}.get(r['id'],230656257)
        print(r['id'],r['workers'],*[round(v/1048576,3) for v in (r['peak'],r['peak']-r['prePeak'],r['maxCharge'])])
elif exp in panels:
    manifest=f'hold{panels[exp]}'
    files=list(csv.DictReader((p.parent/(manifest+'.csv')).open(encoding='utf-8-sig')))
    hashes={r['sha256'] for r in files}
    assert len(hashes)==len(files)
    for path in p.parent.glob('hold*.csv'):
        if path.stem!=manifest:
            assert not hashes.intersection(x.get('sha256') for x in csv.DictReader(path.open(encoding='utf-8-sig')))
    by=defaultdict(list)
    for r in rows(exp):
        i,j=r['file'],r['frame']
        assert r['raw']==min(4194304,int(files[i]['bytes'])-4194304*j)
        assert min(r['enc'],r['dec'])>0
        by[i,j,r['mode']].append(r)
    assert set(by)=={(i,j,m) for i,f in enumerate(files) for j in range((int(f['bytes'])+4194303)//4194304) for m in range(3)}
    for v in by.values():
        assert [r['trial'] for r in v]==list(range(-1,6)) and len({r['packed'] for r in v})==1
    for ext in ['all']+sorted({Path(f['file']).suffix.lower() for f in files}):
        keys=[(i,j) for i,j,m in by if m==0 and (ext=='all' or Path(files[i]['file']).suffix.lower()==ext)]
        print(ext,len(keys),sum(by[i,j,0][0]['raw'] for i,j in keys))
        for m in range(3):
            v=[by[i,j,m] for i,j in keys]
            print(m,sum(q[0]['packed'] for q in v),*[round(sum(median(r[k] for r in q[1:]) for q in v)/1000,3) for k in ('enc','dec')])
        d=[by[i,j,2][0]['packed']-by[i,j,1][0]['packed'] for i,j in keys]
        if exp in (1649,1650,1651,1661,1662,1663,1686,1687,1688):
            assert all(by[i,j,0][0]['packed']==by[i,j,1][0]['packed'] for i,j in keys)
        if exp in (1674,1675,1676,1699,1700,1701,1714,1715,1716,1717):
            changes=[by[i,j,2][0]['packed']-by[i,j,0][0]['packed'] for i,j in keys]
            print('vs',1635 if exp<=1676 else 1682 if exp<=1701 else 1694,sum(changes),sum(x<0 for x in changes),sum(x>0 for x in changes))
        if exp in (1566,1567):assert not any(x>0 for x in d)
        elif exp not in (1524,1577,1578,1585,1586,1606,1607):assert not any(d)
        print('delta',sum(d),sum(x<0 for x in d),sum(x>0 for x in d))
elif exp==1525 or exp-2 in queue_ids:
    [a]=rows(exp)
    assert a['sections']==768 and a['frames']==171
    assert a['custom']>0 and a['rejects']==a['custom']*3
    assert a['flips']%16==0 and a['invalid']==2*a['sections']+3*(a['flips']//8)
    print(a)
else:raise ValueError(exp)
