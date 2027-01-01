"""Verify the sample matrix and report sums of per-block median times."""
import csv
import sys
from pathlib import Path
from statistics import median

path=Path(sys.argv[1])
modes={"1119":list(range(214,223)), "1120":[214,219,*range(223,231)],
       "1123":[232,*range(234,243)],"1124":[232,234,*range(243,253)],
       "1125":[232,234,*range(253,265)],"1126":[232,*range(264,277)],
       "1133":[232,278,285,291,292,293,294,295,296,297,298,299,300,301,302],
       "1134":[232,278,285,303,304,305,306,307,308,309,310,311,312],
       "1144":[316,285,*range(318,327)],
       "1145":[316,318,319,*range(327,337)],
       "1146":[316,318,*range(336,347)],
       "1150":[345,*range(348,362)],
       "1151":[345,362,363,364,365,366,367,368,369,370,371,372,373,374,375],
       "1152":[345,376,377,378,379,380,381,382,383,384,385,386,387,388,389],
       "1153":[345,371,372,384,390,391,392,393,394,395,396,397,398,399,400,401,402,403],
       "1154":[345,404,405,406,407,408,409,410,411,412,413,414,415,416,417],
       "1155":[345,404,405,406,418,419,420,421,422,423,424,425,426,427,428,429,430,431,432],
       "1158":[420,433,434,435,436,437,438,439,440,441,442,443,444,445,446],
       "1159":[420,447,448,449,450,451,452,453,454,455,456,457,458,459,460],
       "1160":[420,450,457,461,462,463,464,465,466,467,468,469,470,471,472],
       "1161":[420,466,468,473,474,475,476,477,478,479,480,481,482,483,484],
       "1180":[548,552,553,554,555,556,557,558,559,560,561,562,563,564,565],
       "1181":[548,566,567,568,569,570,571,572,573,574,575],
       "1186":[573,577,578,579,580,581,582,583,584,585,586,587,588,589,590],
       "1187":[573,584,591,592,593,594,595,596,597,598,599,600,601,602,603],
       "1132":[232,277,278,279,*range(281,291)]}[path.stem]
data={}
with path.open() as f:
    for row in csv.DictReader(f):
        key=(row["set"],int(row["block"]),int(row["trial"]),int(row["mode"]))
        assert key not in data
        data[key]=(int(row["bytes"]),float(row["enc_us"]),float(row["dec_us"]))
groups=["01-easy","02-medium","03-hard"]
assert set(data)=={(g,b,t,m) for g in groups for b in range(16) for t in range(3) for m in modes}
for group in groups:
    def sizes(m):
        return [data[group,b,0,m][0] for b in range(16)]
    def times(m,j):
        return [median(data[group,b,t,m][j] for t in range(3)) for b in range(16)]
    for m in modes:
        for b in range(16):
            assert len({data[group,b,t,m][0] for t in range(3)})==1
        if m<219:
            assert sizes(m)==sizes(214)
        if m==223:
            assert sizes(m)==sizes(219)
        if m in (255,259) and group=="02-medium":
            assert sizes(m)==sizes(234 if m==255 else 232)
        if m==265 and group=="02-medium":
            assert sizes(m)==sizes(264)
        if m in (299,300):
            assert sizes(m)==sizes(285 if m==299 else 278)
        if 303<=m<=308:
            assert sizes(m)==sizes(285)
        if m==316 and 285 in modes:
            assert sizes(m)==sizes(285)
        if m==413:
            assert sizes(m)==sizes(404)
        if 433<=m<=446:assert sizes(m)==sizes(420)
        if 566<=m<=575 and 548 in modes:assert sizes(m)==sizes(548)
        if 591<=m<=602:assert sizes(m)==sizes(584)
        if m==585:assert sizes(m)==sizes(581)
        if m==586:assert sizes(m)==sizes(580)
        if m==587:assert sizes(m)==sizes(584)
        if m==573 and 548 not in modes:
            with (path.parent/"1181.csv").open() as f:
                prior={int(r["block"]):int(r["bytes"]) for r in csv.DictReader(f)
                       if r["set"]==group and int(r["mode"])==573 and r["trial"]=="0"}
            assert sizes(m)==[prior[i] for i in range(16)]
        if 552<=m<=565 and group!="02-medium":assert sizes(m)==sizes(548)
        if m==473:assert sizes(m)==sizes(466)
        if 418<=m<=432 and 345 in modes:
            if group!="01-easy" or m==418:assert sizes(m)==sizes(345)
            if m in (419,420,421,429):
                assert sizes(m)==sizes({419:404,420:406,421:405,429:432}[m])
        if m in (404,405,406) and group=="02-medium":
            assert sizes(m)==sizes(345)
        print(group,m,sum(sizes(m)),*(round(sum(times(m,j))/1000,3) for j in [1,2]),
              sum(a<b for a,b in zip(times(m,1),times(modes[0],1))))
