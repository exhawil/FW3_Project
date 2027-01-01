from pathlib import Path
import sys,csv,statistics
rows=list(csv.DictReader((Path(sys.argv[1])/'times.csv').open()))
assert len(set(r["tiles"] for r in rows))==1 and int(rows[0]["tiles"])>0
print("Active tiles",rows[0]["tiles"])
def measure(n):
    s=[r for r in rows if int(r["method"])==n]
    assert list(map(lambda x:int(x["round"]),s))==list(range(-1,len(s)-1))
    return [float(r["ms"]) for r in s[1:]]
base=measure(0)
for n in sorted({int(r["method"]) for r in rows}):
    t=measure(n)
    assert len(t)==len(base)
    print(n,"%.3f %+.2f%%"%(statistics.median(t),statistics.median((y/x-1)*100 for x,y in zip(base,t))),sum(y<x for x,y in zip(base,t)),len(t))
