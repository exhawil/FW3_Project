import csv,statistics as st
from pathlib import Path
def read(i):
    return list(csv.DictReader((Path(__file__).resolve().parent/f'D{i}.csv').open()))
for id in (301,302,303):
    rows=read(id)
    assert len(rows)=={301:12,302:8,303:16}[id]
    for k in sorted(set(r['arm'] for r in rows)):
        series=[r for r in rows if r['arm']==k]
        print(id,k,'wall, first, finished, reached, done, tail ms, issued, peak MiB',*[round(st.median(v),2) for v in (
            [float(r['ms']) for r in series],
            *[[int(r[c])/1000 for r in series] for c in ['first','finish','join','done']],
            [(int(r['done'])-int(r['join']))/1000 for r in series],
            [int(r['issued']) for r in series],
            [int(r['peak'])/1048576 for r in series])])
for id in [304,306]:
    if not (Path(__file__).resolve().parent/f'D{id}.csv').exists():continue
    rows=read(id)
    for p in ['01-easy','02-medium','03-hard','04-random','all']:
        data=[r for r in rows if r['panel']==p or p=='all']
        a,b=[{(r['panel'],r['round']):r for r in data if r['arm']==str(k)} for k in (148,169)]
        assert a.keys()==b.keys() and len(a)==len(data)//2
        delta=[100*(1-float(b[key]['ms'])/float(a[key]['ms'])) for key in a]
        growth=[(int(b[key]['peak'])-int(a[key]['peak']))/1048576 for key in a]
        print(id,p,*[round(st.median(float(d[key]['ms']) for key in a),2) for d in [a,b]],round(st.median(delta),2),sum(v>0 for v in delta),len(delta),round(st.median(growth),2))
if (Path(__file__).resolve().parent/'D306.csv').exists():
    rows=[dict(r,run=i) for i in (304,306) for r in read(i)]
    assert len(rows)==32
    for p in ['01-easy','02-medium','03-hard','04-random','all']:
        data=[r for r in rows if r['panel']==p or p=='all']
        a,b=[{(r['run'],r['panel'],r['round']):r for r in data if r['arm']==str(k)} for k in (148,169)]
        assert a.keys()==b.keys() and len(a)==len(data)//2
        delta=[100*(1-float(b[key]['ms'])/float(a[key]['ms'])) for key in a]
        growth=[(int(b[key]['peak'])-int(a[key]['peak']))/1048576 for key in a]
        print('combined',p,*[round(st.median(float(d[key]['ms']) for key in a),2) for d in [a,b]],round(st.median(delta),2),sum(v>0 for v in delta),len(delta),round(st.median(growth),2))
    print('sums',*[sum(float(r['ms']) for r in g.values()) for g in (a,b)])
