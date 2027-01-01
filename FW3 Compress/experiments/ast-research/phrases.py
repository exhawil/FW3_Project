"""Require complete runs and report the sum of block medians."""
from statistics import median
from pathlib import Path
from collections import defaultdict
import csv,sys

profiles={
    '1099':list(range(8)),
    '1100':[0,1,*range(7,15)],
    '1101':[0,1,7,15,16],
    '1102':list(range(11)),
    '1103':[0,7,*range(17,25)],
}
def metrics(path):
    return ("explicit","adjusted","bits_saved") if path.stem=="1102" else (
        "sections","literals","tokens","refs","copied")

def load(path):
    cases=defaultdict(dict)
    with open(path,newline="") as f:
        for r in csv.DictReader(f):
            key=(r["set"],int(r["block"]),int(r["mode"]))
            trial=int(r["trial"])
            assert trial not in cases[key]
            cases[key][trial]=tuple(float(r[k]) for k in
                ("bytes","enc_us","dec_us",*metrics(path)))
    groups=sorted({key[0] for key in cases})
    modes=sorted({key[2] for key in cases})
    assert modes==profiles[path.stem],modes
    assert groups==["01-easy","02-medium","03-hard"]
    assert set(cases)=={(group,i,m) for group in groups for i in range(16) for m in modes}
    with open(path.parent/"1092.csv",newline="") as f:
        controls={(r["set"],int(r["block"])):int(r["bytes"]) for r in csv.DictReader(f) if r["mode"]=="79"}
    result={}
    for key,rows in cases.items():
        assert set(rows)=={0,1,2}
        assert len({(r[0],*r[3:]) for r in rows.values()})==1
        result[key]=tuple(map(median,zip(*rows.values())))
        if key[2]==0:
            assert result[key][0]==controls[key[:2]],key
    return result,groups,modes

def size_bound(folder):
    # Give a hypothetical selector free knowledge of the best measured
    # representation of each complete block. No timing comparisons across builds.
    from bound import read
    base=read(folder/"1092.csv")
    choices=defaultdict(set)
    for run in profiles:
        data,groups,_=load(folder/(run+".csv"))
        for (group,i,_),row in data.items():
            choices[group,i].add(int(row[0]))
    assert choices.keys()==base.keys()
    print("set control best_possible zstd4 gap_remaining")
    for group in groups:
        keys=[(group,i) for i in range(16)]
        control=sum(base[key][79][0] for key in keys)
        best=sum(min(choices[key]) for key in keys)
        target=sum(base[key][4][0] for key in keys)
        print(group,control,best,target,best-target)

if __name__=="__main__":
    if sys.argv[1]=="--bound":
        size_bound(Path(sys.argv[2]))
        sys.exit()
    data,groups,modes=load(Path(sys.argv[1]))
    for name in groups:
        print(name,"mode bytes enc_ms dec_ms",*metrics(Path(sys.argv[1])))
        for m in modes:
            n,t,u,*details=map(sum,zip(*(data[name,i,m] for i in range(16))))
            print(m,int(n),round(t/1000,3),round(u/1000,3),*map(int,details))
