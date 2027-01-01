"""Verify the complete rotating trial matrix, then report per-set medians."""
import csv
from pathlib import Path
from statistics import median
import sys

def summarize(path, workers):
    with path.open(newline="") as f:
        rows = list(csv.DictReader(f))
    names = ["01-easy", "02-medium", "03-hard", "04-random"]
    modes = [0,79,148,149] if any(r["mode"]=="148" for r in rows) else [0,1,4,79]
    if any(r["mode"]=="151" for r in rows):
        modes = [0,79,149,151]
    if any(r["mode"]=="178" for r in rows):
        modes = [0,151,178,179]
    if path.parent.name=="1111" or any(r["mode"]=="195" for r in rows):
        modes = [0,179,192,195]
    if path.parent.name=="1112" or any(r["mode"]=="205" for r in rows):
        modes = [179,195,203,205]
    if path.parent.name=="1116" or any(r["mode"]=="214" for r in rows):
        modes = [0,195,213,214]
    streams = path.parent.name=="1121" or any(r["mode"]=="231" for r in rows)
    if streams:
        modes = [214,231,232,233]
    planned=path.parent.name=="1140" or any(r["mode"]=="317" for r in rows)
    if planned:
        modes=[285,315,316,317]
    segments=path.parent.name=="1147" or any(r["mode"]=="346" for r in rows)
    if segments:
        modes=[316,343,345,346]
    history=path.parent.name=="1156" or any(r["mode"]=="421" for r in rows)
    density=path.parent.name=="1174" or any(r["mode"]=="550" for r in rows)
    scan=path.parent.name=="1171" or any(r["mode"]=="507" for r in rows)
    extent=path.parent.name=="1182" or any(r["mode"]=="572" for r in rows)
    overlap=path.parent.name=="1188" or any(r["mode"]=="588" for r in rows)
    tile=overlap or extent or density or scan or path.parent.name=="1162" or any(r["mode"]=="486" for r in rows)
    striped=path.parent.name=="1164" or any(r["mode"]=="489" for r in rows)
    compare=path.parent.name=="1165" or any(r["mode"]=="490" for r in rows)
    if tile:
        modes=[486,487,488,489] if striped else [420,466,485,486]
        if compare:modes=[420,486,488,490]
        if scan:modes=[420,488,507,534]
        if density:modes=[420,534,548,550]
        if extent:modes=[548,567,572,573]
        if overlap:modes=[573,584,588,596]
    if history:
        modes=[345,419,420,421]
    tags=path.parent.name=="1128" or any(r["mode"]=="278" for r in rows)
    short_keys=path.parent.name=="1135" or any(r["mode"]=="314" for r in rows)
    fractional = tags or short_keys or path.parent.name=="1127" or any(r["mode"]=="269" for r in rows)
    if fractional:
        modes = [232,277,278,279] if tags else [232,267,269,271]
        if short_keys:
            modes = [232,285,313,314]
    if any(r["mode"]=="152" for r in rows):
        modes = [0,151,152,153]
        names = names[2:]
    order = [(name,t,modes[(j+t+1)%4]) for name in names for t in range(-1,4) for j in range(4)]
    assert [(r["set"],int(r["trial"]),int(r["mode"])) for r in rows] == order
    sums = {}
    for name in names:
        for mode in modes:
            cases = [r for r in rows if r["set"] == name and int(r["mode"]) == mode]
            assert all(int(r["workers"]) == workers for r in cases)
            assert len({r["bytes"] for r in cases}) == 1
            fields=("flat","filtered" if tile else "text","other")
            assert len({tuple(r[k] for k in fields) for r in cases}) == 1
            counts = [int(cases[0][k]) for k in fields]
            assert sum(counts) == (146 if streams or fractional or planned or segments or history or tile or mode in (79,148,149,151,152,153,178,179,192,195,203,205,213,214) else 0)
            if tile:
                if scan:
                    if mode==488:filter_counts=counts
                    if mode>488:assert counts==filter_counts and int(cases[0]["bytes"])==sums[name,488][0]
                if compare and mode==488:
                    assert counts==filter_counts and int(cases[0]["bytes"])==sums[name,486][0]
                if compare and mode==486:
                    filter_counts=counts
                if overlap:
                    if mode==573:reference=counts
                    else:assert counts==reference
                    if mode==596:assert int(cases[0]["bytes"])==sums[name,584][0]
                    if name=="04-random" and mode!=573:assert int(cases[0]["bytes"])==sums[name,573][0]
                elif extent:
                    if mode==548:reference=counts
                    else:assert counts==reference and int(cases[0]["bytes"])==sums[name,548][0]
                elif striped:
                    if mode==486:reference=counts
                    else:assert counts==reference and int(cases[0]["bytes"])==sums[name,486][0]
                elif mode==420:
                    reference=counts
                    assert counts[1]==0
                else:
                    assert counts[0]==reference[0]
                    if name=="02-medium":assert counts[1]>0
                    if not counts[1]:assert int(cases[0]["bytes"])==sums[name,420][0]
            if history:
                if mode==345:reference=counts
                else:
                    assert counts==reference
                    if not reference[1]:
                        assert int(cases[0]["bytes"])==sums[name,345][0]
                if name=="01-easy":assert counts[1]>0
            if segments:
                if mode==316:reference=counts
                else:
                    assert counts==reference
                    if reference[0]==146:
                        assert int(cases[0]["bytes"])==sums[name,316][0]
            if planned:
                if mode==285:reference=counts
                else:assert counts==reference and int(cases[0]["bytes"])==sums[name,285][0]
            if fractional:
                if mode==232:
                    reference=counts
                else:
                    if mode in (313,314):
                        assert counts==reference
                        if mode==313 and not reference[1]:
                            assert int(cases[0]["bytes"])==sums[name,285][0]
                    else:
                        assert counts==[reference[0],0,sum(reference[1:])]
                    if reference[0]==146:
                        assert int(cases[0]["bytes"])==sums[name,232][0]
            if mode==151:
                selection=counts
            if mode in (178,179) and 151 in modes:
                assert counts==selection
                if not counts[2]:
                    assert int(cases[0]["bytes"])==sums[name,151][0]
            if mode==179 and 195 in modes:
                selection=counts
            if streams:
                if mode==214:
                    selection=counts
                else:
                    assert counts==selection and int(cases[0]["bytes"])==sums[name,214][0]
            elif mode==195 and 214 in modes:
                selection=counts
            elif mode in (213,214):
                assert counts==selection and int(cases[0]["bytes"])==sums[name,195][0]
            elif mode in (192,195,203,205):
                assert counts==selection and int(cases[0]["bytes"])==sums[name,179][0]
            n = int(cases[0]["bytes"])
            times = [[float(r[k]) for r in cases[1:]] for k in ("enc_ms","dec_ms")]
            e,d = map(median,times)
            assert min(e,d,n)>0
            sums[name,mode] = n,e,d
            if mode==151 and 149 in modes:
                assert n == sums[name,149][0] + 146*9
            if mode in (152,153):
                assert n == sums[name,151][0]
            print(workers,name,mode,n,round(e,3),round(d,3),*counts)
            control=573 if overlap else 548 if extent else 420
            if (compare or scan or density or extent or overlap) and name=="02-medium" and mode!=control:
                base=[r for r in rows if r["set"]==name and int(r["mode"])==control and int(r["trial"])>=0]
                wins=[sum(float(a[key])<float(b[key]) for a,b in zip(cases[1:],base)) for key in ("enc_ms","dec_ms")]
                print("vs",control,workers,mode,"bytes saved",sums[name,control][0]-n,
                      "time change %",*(round(100*(t/ref-1),2) for t,ref in zip((e,d),sums[name,control][1:])),
                      "wins out of 4",*wins)
    for mode in modes:
        n,e,d = map(sum, zip(*(sums[name,mode] for name in names)))
        kb=610000*len(names)
        print(workers,"all",mode,n,round(e,3),round(d,3),round(kb/e,2),round(kb/d,2))
    return {k:v[0] for k,v in sums.items()}

if __name__ == "__main__":
    root=Path(sys.argv[1])
    one=summarize(root/"one.csv",1)
    many=summarize(root/"multi.csv",20)
    assert one==many
    if any(("02-medium",m) in one for m in (269,278,314,317,346,421,486,534,572,588)):
        peak_modes=(232,267,269,271)
        if ("02-medium",588) in one:
            peak_modes=(573,584,588,596)
            with (root.parent/"1182"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if int(r["mode"])==573:assert int(r["bytes"])==one[r["set"],573]
        elif ("02-medium",572) in one:
            peak_modes=(548,567,572,573)
            with (root.parent/"1174"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if int(r["mode"])==548:assert int(r["bytes"])==one[r["set"],548]
        elif ("02-medium",550) in one:
            peak_modes=(420,534,548,550)
            with (root.parent/"1171"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if int(r["mode"]) in (420,534):assert int(r["bytes"])==one[r["set"],int(r["mode"])]
        elif ("02-medium",534) in one:
            peak_modes=(420,488,507,534)
            with (root.parent/"1165"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if int(r["mode"]) in (420,488):assert int(r["bytes"])==one[r["set"],int(r["mode"])]
        elif ("02-medium",490) in one:
            peak_modes=(420,486,488,490)
            with (root.parent/"1162"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    for m in peak_modes:
                        if int(r["mode"])=={420:420,486:486,488:486,490:466}[m]:
                            assert int(r["bytes"])==one[r["set"],m]
        elif ("02-medium",489) in one:
            peak_modes=(486,487,488,489)
            with (root.parent/"1162"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if r["mode"]=="486":assert int(r["bytes"])==one[r["set"],486]
        elif ("02-medium",486) in one:
            peak_modes=(420,466,485,486)
            with (root.parent/"1156"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if r["mode"]=="420":assert int(r["bytes"])==one[r["set"],420]
        if ("02-medium",421) in one:
            peak_modes=(345,419,420,421)
            with (root.parent/"1147"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if r["mode"]=="345":
                        assert int(r["bytes"])==one[r["set"],345]
        if ("02-medium",346) in one:
            peak_modes=(316,343,345,346)
            with (root.parent/"1140"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if r["mode"]=="316":
                        assert int(r["bytes"])==one[r["set"],316]
        if ("02-medium",317) in one:
            peak_modes=(285,315,316,317)
            with (root.parent/"1135"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if r["mode"]=="285":
                        assert int(r["bytes"])==one[r["set"],285]
        if ("02-medium",314) in one:
            peak_modes=(232,285,313,314)
        if ("02-medium",278) in one:
            peak_modes=(232,277,278,279)
            with (root.parent/"1127"/"one.csv").open(newline="") as f:
                mapping={232:232,267:277,269:278,271:279}
                for r in csv.DictReader(f):
                    assert int(r["bytes"])==one[r["set"],mapping[int(r["mode"])]]
        if ("02-medium",232) in one:
            with (root.parent/"1121"/"one.csv").open(newline="") as f:
                for r in csv.DictReader(f):
                    if r["mode"]=="232":
                        assert int(r["bytes"])==one[r["set"],232]
        with (root/"peak.csv").open(newline="") as f:
            peaks=list(csv.DictReader(f))
        assert [(int(r["workers"]),int(r["mode"])) for r in peaks]==[
            (w,m) for w in (1,20) for m in peak_modes]
        for r in peaks:
            assert int(r["bytes"])==one["01-easy" if 421 in peak_modes else "02-medium",int(r["mode"])]
            values=[int(r[k]) for k in ("peak_ws","peak_commit")]
            assert min(values)>0
            print("peak MiB",r["workers"],r["mode"],*(round(v/1048576,3) for v in values))
    if ("02-medium",231) in one:
        with (root.parent/"1116"/"one.csv").open(newline="") as f:
            for r in csv.DictReader(f):
                if r["mode"]=="214":
                    assert int(r["bytes"])==one[r["set"],214]
    if ("02-medium",195) in one:
        with (root/"peak.csv").open(newline="") as f:
            samples=list(csv.DictReader(f))
        modes=(179,195,203,205) if ("02-medium",205) in one else (0,179,192,195)
        fused=("02-medium",214) in one
        if fused:modes=(0,195,213,214)
        assert [(int(r["workers"]),int(r["mode"])) for r in samples]==[
            (w,m) for w in (1,20) for m in modes]
        for r in samples:
            m=int(r["mode"])
            assert int(r["bytes"])==one["03-hard" if fused else "02-medium",m]
            peaks=[int(r[field]) for field in ("peak_ws","peak_commit")]
            assert min(peaks)>0
            print("peak MiB",r["workers"],m,*(round(v/1048576,2) for v in peaks))
        with (root.parent/("1111" if fused else "1107")/"one.csv").open(newline="") as f:
            for r in csv.DictReader(f):
                m=int(r["mode"])
                if m in modes:
                    assert one[r["set"],m]==int(r["bytes"])

