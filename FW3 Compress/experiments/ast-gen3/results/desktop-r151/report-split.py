import csv,sys,statistics as st,collections as c
M=st.median
runs=c.defaultdict(list)
for row in csv.DictReader(open(sys.argv[1])):
    key=tuple(map(int,(row[k] for k in ('workers','reverse','round','arm'))))
    runs[(row['panel'],*key)].append({k:float(v) for k,v in row.items() if k!='panel'})
out=c.defaultdict(list)
for (name,n,rev,i,arm),rs in sorted(runs.items()):
    assert len(rs)==146 and all(r['block']==j for j,r in enumerate(rs))
    t=rs[0]
    sums={k:sum(r[k] for r in rs) for k in ('bytes','probe','inner','wrap','move','unpack','outer')}
    sums.update({k:t[k] for k in ('packms','restorems','packcycles','restorecycles')})
    sums.update(skips=sum(bool(r['skip']) for r in rs),direct=sum(r['kind']==6 for r in rs))
    out[name,n,arm].append(sums)
    if n==1 and not rev and not i and arm==2:
        print(name,c.Counter((int(r['profile']),int(r['kind'])) for r in rs))
    if arm==3:
        assert all(r['bytes']==u['bytes']-2*int(r['kind']==10) for r,u in zip(rs,runs[name,n,rev,i,2]))
assert len(runs)==80
with open('split.csv','w',newline='') as f:
    w=csv.writer(f,lineterminator='\n')
    w.writerow(['panel','threads','arm',*sums,'vs2_pct','wins'])
    for (name,n,arm),rows in out.items():
        assert len(rows)==(8 if n==1 else 12)
        ref=out[name,n,2]
        pct=[100*(x['packms']/y['packms']-1) for x,y in zip(rows,ref)]
        w.writerow([name,n,arm,*[round(M(r[k] for r in rows),3) for k in sums],round(M(pct),2),sum(t<0 for t in pct)])
