from pathlib import Path
import statistics as st, csv
lab=Path(__file__).resolve().parent
def trace(path,width):
    rows=[{k:int(v) for k,v in r.items()} for r in csv.DictReader(path.open())]
    def analyze(jobs):
        assert sorted(j['ordinal'] for j in jobs)==list(range(len(jobs)))
        last=max(jobs,key=lambda j:j['end'])
        freq=last['freq']/1000
        wall=last['dispatch']
        assert all(0<=j['start']<=j['end']<=wall for j in jobs)
        def total(f):return sum(f(j) for j in jobs)/freq
        busy=total(lambda r:r['end']-r['start'])/width
        tail=sum(wall-max([j['end'] for j in jobs if j['worker']==t] or [0]) for t in range(width))/freq/width
        return [wall/freq,busy,tail,total(lambda j:j['search'])/width,total(lambda j:j['search'] if j['kind']<15 else 0)/width,
            last['publish']/freq,(last['end']-last['start'])/freq,last['search']/freq,last['idx'],last['ordinal']]
    for a in [0,1]:
        rr=[j for j in rows if j['arm']==a]
        for w in sorted(set(j['window'] for j in rr)):
            groups=[[j for j in rr if j['window']==w and j['trial']==i] for i in range(3)]
            values=list(zip(*(analyze(g) for g in groups)))
            print(path.stem,a,w,len(groups[0]),*[round(st.mean(x),3) for x in values[:-2]],values[-2],values[-1])
if __name__=='__main__':
    for f in sorted((lab/'D543').glob('*.csv')):trace(f,20)
