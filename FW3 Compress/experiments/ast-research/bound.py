"""Lower bound on coded size under two measured time budgets. No solver required."""
import csv
from collections import defaultdict
from decimal import Decimal
from pathlib import Path
from statistics import median
import sys

def read(path):
    rows = defaultdict(dict)
    with open(path, newline="") as f:
        for r in csv.DictReader(f):
            key = (r["set"], int(r["block"]), int(r["mode"]))
            trial = int(r["trial"])
            assert trial not in rows[key]
            rows[key][trial] = (int(r["bytes"]), int(Decimal(r["enc_us"])*100),
                                int(Decimal(r["dec_us"])*100))
    blocks = defaultdict(dict)
    for (name, block, mode), samples in rows.items():
        assert samples.keys() == {0, 1, 2}
        assert len({x[0] for x in samples.values()}) == 1
        blocks[name, block][mode] = tuple(map(median, zip(*samples.values())))
    classes = {"01-easy":16, "02-medium":16, "03-hard":16, "04-random":2}
    modes = next(iter(blocks.values()))
    if 154 in modes or 166 in modes:
        assert set(blocks)=={(name,i) for name in list(classes)[:3] for i in range(16)}
        expected=({0,1,4,79,93,97,98,161,164,*range(166,178)} if 166 in modes
                  else {0,1,4,79,84,88,89,93,97,98,*range(154,166)})
        assert all(r.keys()==expected for r in blocks.values())
        original=read(path.parent/("1105.csv" if 166 in modes else "1092.csv"))
        for key,row in blocks.items():
            for mode in expected & original[key].keys():
                assert row[mode][0]==original[key][mode][0],(key,mode)
            if 166 in modes:
                assert row[166][0]==row[161][0] and row[167][0]==row[164][0]
        return blocks
    if 139 in modes:
        assert set(blocks)=={(name,i) for name in ("03-hard","04-random") for i in range(16)}
        assert all(r.keys()=={0,1,4,6,79,*range(139,148)} for r in blocks.values())
        return blocks
    if 81 in modes or 111 in modes:
        assert set(blocks) == {(name,i) for name in list(classes)[:3] for i in range(16)}
        keys = ({0,1,4,79,*range(81,111)} if 81 in modes else
                {0,1,4,79,84,88,89,93,97,98,*range(111,139)})
        assert all(r.keys()==keys for r in blocks.values())
        return blocks
    expected = {(name,i) for name,count in classes.items() for i in range(count)}
    if any(k[0].startswith("hold-") for k in blocks):
        expected.update(("hold-"+name,i) for name in classes for i in range(14))
        corrected = any(k[0].startswith("new-") for k in blocks)
        if corrected:
            expected.update(("new-"+name,i) for name in classes for i in range(10))
        assert set(blocks) == expected
        for (name,_), r in blocks.items():
            if name in classes:
                modes = {0,1,4,22,23,42,45,*range(53,79)} if corrected else {0,1,4,22,23,42,*range(44,53)}
            else:
                modes = {0,1,4,22,54 if corrected else 45}
            assert r.keys() == modes
        return blocks
    assert set(blocks) == expected
    modes = 1+max(key[-1] for key in rows)
    assert modes in (14,20,30,44,53,79) and all(set(range(modes)) == r.keys() for r in blocks.values())
    if modes >= 20:
        for r in blocks.values():
            assert r[12][0] == r[14][0] and r[13][0] == r[15][0]
    return blocks

def total(blocks, mode):
    return tuple(map(sum, zip(*(row[mode] for row in blocks))))

def report(name, blocks):
    # If E and D are budgets, then for every feasible set of choices
    # sum(size) >= sum(min(size+a*encode+b*decode)) - a*E - b*D, a,b >= 0.
    # Measured times are integer hundredths of a microsecond.
    _, enc, dec = total(blocks, 1)
    target = total(blocks, 4)[0]
    def cost(a, b):
        return sum(min(100*n+a*t+b*u for n,t,u in row.values()) for row in blocks)-a*enc-b*dec
    best = (cost(0, 0), 0, 0)
    for step in [128,32,8,2,1]:
        _, x, y = best
        best = max((cost(a,b),a,b) for a in range(max(0,x-step*6),x+step*6+1,step)
                                  for b in range(max(0,y-step*6),y+step*6+1,step))
    value, a, b = best
    lower = (value+99)//100
    print(name, "size_target", target, "best_size",cost(0,0)//100,
          "lower_bound",lower,"gap",lower-target,"weights",a,b)
    for mode in sorted(blocks[0]):
        n,t,u = total(blocks,mode)
        print(mode, n, round(t/1e5,3), round(u/1e5,3))

if __name__ == "__main__":
    data = read(Path(sys.argv[1]))
    if 13 in next(iter(data.values())) and len(next(iter(data.values())))>14:
        report("original_modes", [{j:r[j] for j in range(14)} for r in data.values()])
    for group in sorted({key[0] for key in data}):
        report(group, [v for k,v in data.items() if k[0]==group])
    report("combined", [v for k,v in data.items() if not k[0].startswith(("hold-","new-"))])
    for tag in ("hold-", "new-"):
        validation = [v for k,v in data.items() if k[0].startswith(tag)]
        if validation:
            report(tag+"validation",validation)
