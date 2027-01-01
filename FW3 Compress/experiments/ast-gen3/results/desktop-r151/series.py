import csv,sys,collections,statistics
from pathlib import Path
def series(label,path):
    runs=collections.defaultdict(list)
    for r in csv.DictReader(open(path)):
        runs[tuple(r[k] for k in ('panel','workers','reverse','round','arm'))].append(r)
    with open(label+'-pairs.csv','w',newline='') as f:
        out=csv.writer(f,lineterminator='\n')
        out.writerow(['panel','workers','reverse','round','arm','bytes','split','skip','pack','unpack','pc','dc'])
        for key,blocks in sorted(runs.items()):
            assert len(blocks)==146
            vals=[blocks[0][k] for k in ('packms','restorems','packcycles','restorecycles')]
            out.writerow([*key,sum(int(b['bytes']) for b in blocks),sum(b['kind']=='10' for b in blocks),sum(int(b['skip'])!=0 for b in blocks),*vals])
def compare(file,a,b):
    by=collections.defaultdict(dict)
    for r in csv.DictReader(open(file)):
        if int(r['round'])<0:continue
        by[r['panel'],r['workers']].setdefault(r.get('reverse','')+','+r['round'],{})[int(r['arm'])]=r
    for key,pairs in sorted(by.items()):
        assert len(pairs) in (4,6,8,12)
        out=list(key)
        for field in ('pack','unpack','pc','dc'):
            ratios=[100*(float(rs[b][field])/float(rs[a][field])-1) for rs in pairs.values()]
            if field in ('pack','unpack'):
                for arm in (a,b):
                    out.append('%.3f'%statistics.median(float(rs[arm][field]) for rs in pairs.values()))
            out.extend(['%+.2f'%statistics.median(ratios),str(sum(r<0 for r in ratios))])
        print(' '.join(out))
if len(sys.argv)>1:
    for lab,path in zip(('block','split'),sys.argv[1:]):
        series(lab,path)
for file in ('block-pairs.csv','split-pairs.csv'):
    print(file);compare(file,2,3)
if Path('stream.csv').exists():
    print('stream.csv');compare('stream.csv',148,154)
