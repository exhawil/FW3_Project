"""Verify the four-way 2023 run and compare paired wall times."""
import csv
import sys
from pathlib import Path
from statistics import median

results = Path(__file__).resolve().parent / "results"
ids = (1981, 1989, 2022, 2021)
order = ((0,1,3,2),(1,2,0,3),(2,3,1,0),(3,0,2,1))
panels = ("01-easy","02-medium","03-hard","04-random")

def read(path):
    with path.open(encoding="utf-8-sig") as f:
        return list(csv.DictReader(f))

def ledger(i):
    return [tuple(map(int,r.values())) for r in read(results/f"{i}.csv")]

def collect(base):
    parts = []
    for name in panels:
        with (base/f"2023-{name}.csv").open(encoding="utf-8-sig") as f:
            assert next(f).strip() == "group,"+name
            part = list(csv.DictReader(f))
            assert len(part) == 80*146
            parts.extend(dict(set=name[1], **r) for r in part)
    return parts

def verify(rows, ref):
    it = iter(rows)
    totals = {}
    for i,name in enumerate(panels,1):
        frames = [r for r in ref if r[0]==i and r[3]==18]
        assert len(frames)==146 and sum(r[2] for r in frames)==610000000
        for layout in ("single","parallel"):
            for t in range(-1,4):
                for m in order[max(t,0)]:
                    for op in "ed":
                        wall = set()
                        cycles = 0
                        for _,frame,n,_,z,*_ in frames:
                            r = next(it)
                            assert (int(r["set"]),r["layout"],int(r["trial"]),int(r["mode"]),int(r["codec"]),r["op"]) == (i,layout,t,m,ids[m],op)
                            assert (int(r["frame"]),int(r["raw"]),int(r["packed"])) == (frame,n,z)
                            assert int(r["cycles"])>0 and 0<=int(r["worker"])<(1 if layout=="single" else 20)
                            if layout=="single":
                                assert r["cpu"]==r["end_cpu"]=="0"
                            cycles += int(r["cycles"])
                            wall.add(float(r["wall"]))
                        assert len(wall)==1 and min(wall)>0
                        totals[i,layout,op,ids[m],t] = (wall.pop(),cycles)
        print(name, sum(r[4] for r in frames))
        for layout in ("single","parallel"):
            for op in "ed":
                def series(id,metric=0):
                    return [totals[i,layout,op,id,t][metric] for t in range(4)]
                def change(a,b,metric=0):
                    ratios = [100*(y/x-1) for x,y in zip(series(a,metric),series(b,metric))]
                    return f"{median(ratios):+.2f}({sum(v<0 for v in ratios)})"
                print(layout,op,*[round(median(series(id)),2) for id in ids],
                      *[change(a,b) for a,b in [(1981,1989),(1981,2022),(1981,2021),(1989,2021),(2022,2021)]],
                      "cycles",change(1981,2021,1))
    assert next(it,None) is None

if __name__=="__main__":
    ref = ledger(1993)
    assert len(ref)==1168 and ref==ledger(2021)==ledger(2022)
    target = results/"2023.csv"
    rows = collect(Path(sys.argv[1])) if len(sys.argv)>1 else read(target)
    verify(rows,ref)
    if len(sys.argv)>1:
        with target.open("w",encoding="ascii",newline="") as f:
            w = csv.DictWriter(f,fieldnames=rows[0].keys(),lineterminator="\n")
            w.writeheader()
            w.writerows(rows)
