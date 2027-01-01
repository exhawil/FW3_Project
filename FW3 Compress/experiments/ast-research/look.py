"""Verify byte counts, classify active blocks and compare paired medians."""
from pathlib import Path
from statistics import median
import csv,sys
from bound import read

path=Path(sys.argv[1])
with path.open(newline="") as f:
    rows=list(csv.DictReader(f))
ref=read(path.parent/"1106.csv")
modes={"1108":list(range(179,188)),"1109":[179,*range(188,195)],
       "1110":[179,188,189,192,*range(195,203)]}[path.stem]
data={}
for r in rows:
    key=(r["set"],int(r["block"]))
    trial=int(r["trial"])
    m=int(r["mode"])
    assert (key,trial,m) not in data
    data[key,trial,m]=(int(r["bytes"]),float(r["enc_us"]),float(r["dec_us"]))
assert data.keys()=={(key,t,m) for key in ref for t in range(3) for m in modes}
for key in ref:
    assert len({data[key,t,m][0] for t in range(3) for m in modes})==1
for group in ("01-easy","02-medium","03-hard","all"):
    keys=[key for key in ref if group=="all" or key[0]==group]
    active=[k for k in keys if data[k,0,179][0]==ref[k][175][0]+9]
    if group=="02-medium":assert keys==active
    print(group,"consistent_with_175",len(active),"/",len(keys))
    def times(m,which):
        return [median(data[key,t,m][which] for t in range(3)) for key in keys]
    control=times(179,1)
    for m in modes:
        e=times(m,1)
        print(m,sum(data[k,0,m][0] for k in keys),round(sum(e)/1000,3),
              round(sum(times(m,2))/1000,3),sum(x<y for x,y in zip(e,control)))
