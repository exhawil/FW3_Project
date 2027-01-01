from pathlib import Path
from statistics import median
import csv
root=Path(__file__).resolve().parent
def trials(where,panel,reverse=False):
    rows=list(csv.DictReader((root/where/(panel+'.csv')).open()))
    assert len(rows)==10 and len({r['bytes'] for r in rows})==1
    for trial in range(4):
        pair=[row for row in rows if int(row['trial'])==trial]
        pair.sort(key=lambda row:int(row['arm']),reverse=reverse)
        assert sorted(row['arm'] for row in pair)==['0','1']
        yield pair
for panel in ['01-easy','02-medium','03-hard','04-random','05-dll']:
    pairs=list(trials('independent' if panel=='05-dll' else 'panels',panel))
    if panel in ['02-medium','04-random']:
        pairs.extend(trials('reversed',panel,True))
    assert len({r['bytes'] for pair in pairs for r in pair})==1
    print(panel,len(pairs),pairs[0][0]['bytes'])
    for field in ['pack_ms','unpack_ms','pack_peak','unpack_peak']:
        scale=1048576 if field.endswith('peak') else 1
        a,b=zip(*[[float(row[field])/scale for row in pair] for pair in pairs])
        changes=[y/x-1 for x,y in zip(a,b)]
        print(field,'%.3f %.3f %+.3f%%'%(median(a),median(b),100*median(changes)),sum(y<x for x,y in zip(a,b)))
