import sys,csv
from pathlib import Path
for f in sorted(Path(sys.argv[1]).glob('counts-*.csv')):
    print(f.stem)
    with f.open() as handle:
        items=list(csv.reader(handle))[1:]
    assert len(items)==24
    print('policy,continuation,reach,total,tag,valid,farther,cover,pay,residual,margin')
    for row in items:
        if int(row[3]):print(','.join(row))
    print('all,all,all,'+','.join(str(sum(map(int,x))) for x in list(zip(*items))[3:]))
