"""Validate complete per-frame traces and compare matched CPU placements."""
from collections import defaultdict,Counter
from pathlib import Path
from statistics import median,mean
import csv,sys

root=Path(sys.argv[1])
methods=int(sys.argv[2]) if len(sys.argv)>2 else 1
rounds=3 if methods==1 else 6
layouts={"mixed":51,"short":51,"medium":146}
reference={}
timing={}
frame_times=defaultdict(list)
def inspect(path,w):
    with path.open(newline="") as f:
        rows=[{k: v if k in ('set','op') else float(v) if k in ('start','stop','push','wall') else int(v)
               for k,v in r.items()} for r in csv.DictReader(f)]
    expected=[(name,t,(t+j+1)%methods,op,i) for name,n in layouts.items()
              for t in range(-1,rounds) for j in range(methods) for op in "ed" for i in range(n)]
    assert [(r["set"],r["trial"],r["method"],r["op"],r["frame"]) for r in rows]==expected,path
    table=defaultdict(list)
    for r in rows:
        assert r["workers"]==w and 0<=r["worker"]<w and r["cycles"]>0
        assert 0<=r["start"]<r["stop"]<=r["wall"] and r["push"]<=r["wall"]
        table[r["set"],r["method"],r["op"],r["trial"]].append(r)
    print("workers",w,"eff",sorted({(r['core'],r['eff']) for r in rows}))
    result={}
    for (name,m,op,t),batch in table.items():
        n=sum(r["bytes"] for r in batch)
        assert sum(r["raw"] for r in batch)==(610000000 if name=="medium" else 51*4194304)
        if name=="medium" and m==0:assert n==237087576
        sizes=[(r["raw"],r["bytes"],r["tag"]) for r in batch]
        assert sizes==reference.setdefault((name,m),sizes)
        wall=batch[0]["wall"]
        assert all(r['wall']==wall for r in batch)
        finish=[0.]*w
        work=0.
        for r in sorted(batch,key=lambda x:x["start"]):
            j=r["worker"]
            assert finish[j]<=r["start"]
            finish[j]=r["stop"]
            work+=r['stop']-r['start']
            if t>=0 and r["core"]==r["finish"]:
                frame_times[w,name,m,op,r["frame"]].append((r["eff"],r["stop"]-r["start"],r["cycles"]))
        tail=max(finish)-mean(finish)
        result[name,m,op,t]=(wall,work/w,100*work/(w*wall),tail,wall-max(finish),
                            batch[0]["faults"],batch[0]["push"],sum(r["cycles"] for r in batch)/1e6)
    for name in layouts:
        for op in "ed":
            for m in range(methods):
                cold=result[name,m,op,-1]
                samples=[result[name,m,op,t] for t in range(rounds)]
                values=list(map(median,zip(*samples)))
                timing[w,name,m,op]=values
                print(name,op,m,"cold",round(cold[0],3),cold[5],"warm",*(round(x,3) for x in values))
    return table
tables={w:inspect(root/f"w{w}.csv",w) for w in (1,8,12,20) if (root/f"w{w}.csv").exists()}
if methods==1:
    assert set(tables)=={1,8,12,20}
    for name in layouts:
        for op in "ed":
            cold=timing[1,name,0,op]
            multi=timing[20,name,0,op]
            print("scaling",name,op,round(cold[0]/multi[0],2),"serial/20",round(cold[1]/20,3),
                  "extra work",round(multi[1]-cold[1]/20,3),"idle",round(multi[0]-multi[1],3))
    for op in "ed":
        classes=defaultdict(list)
        for r in tables[20]["medium",0,op,0]:
            key=("medium",0,op,r["frame"])
            seq=[frame_times[(w,*key)] for w in (1,8,12,20)]
            if not all(seq):continue
            label="filtered" if r["tag"]==243 else "regular"
            base=median(v[1] for v in seq[0])
            vals=[median(v[1] for v in s)/base for s in seq[1:3]]
            for cls,x,cycles in seq[-1]:
                classes[label,cls].append([*vals,x/base])
        for c,samples in classes.items():
            print("relative",op,c,len(samples),*(round(median(x),3) for x in zip(*samples)))
else:
    assert {1,20}.issubset(tables)
    for (w,name,m,op),v in timing.items():
        if not m:continue
        assert reference[name,m]==reference[name,0]
        wins=sum(tables[w][name,m,op,t][0]["wall"]<tables[w][name,0,op,t][0]["wall"] for t in range(rounds))
        n=sum(x[1] for x in reference[name,m])
        base=sum(x[1] for x in reference[name,0])
        print("delta",w,name,m,op,n-base,round(100*(v[0]/timing[w,name,0,op][0]-1),2),"wins",wins,rounds)


if root.name=="1179":
    for w,table in tables.items():
        with (root.parent/"1178"/f"w{w}.csv").open(newline="") as f:
            original=list(csv.DictReader(f))
        assert [(r["set"],r["op"],int(r["frame"]),int(r["bytes"])) for r in original]==[
            (r["set"],r["op"],r["frame"],r["bytes"]) for b in table.values() for r in b]
        for name in layouts:
            for op in "ed":
                stages=["parse","entropy","literal","commands","init","hash","select","filter"] if op=="e" else ["inverse"]
                for kind in ("general","text","sparse","filtered"):
                    rows=[r for t in range(rounds) for r in table[name,0,op,t] if
                          ("filtered" if r["tag"]==243 else {74:"general",77:"text",42:"sparse"}[r["route"]])==kind]
                    if not rows:continue
                    costs=[sum(r[k] for r in rows)/1e6/len(rows) for k in stages]
                    if op=="e" and kind!="sparse":assert min(costs[:2])>0
                    if kind=="filtered":assert costs[-1]>0
                    print("stages",w,name,op,kind,len(rows)//rounds,round(mean(r["stop"]-r["start"] for r in rows),4),
                          *(round(x,4) for x in costs))

