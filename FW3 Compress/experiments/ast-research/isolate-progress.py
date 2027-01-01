"""Reconcile fixed panel sizes and show the last measured Silesia gaps."""
import csv
from pathlib import Path
root=Path(__file__).parent/'results'
def read(name):
    with (root/name).open(encoding='utf-8-sig') as f:
        return list(csv.DictReader(f))

old=read('1088/one.csv')+read('1088/multi.csv')
frames=read('1911.csv')
assert frames==read('1928.csv')==read('1929.csv')
assert all(r['identical']=='1' for r in frames)
total=[0,0,0]
for i in range(1,5):
    sizes=[]
    for mode in ('0','4'):
        a=[r for r in old if int(r['set'][:2])==i and r['mode']==mode]
        assert sorted((int(r['workers']),int(r['trial'])) for r in a)==[(w,t) for w in (1,20) for t in range(-1,4)]
        size,={int(r['bytes']) for r in a}
        sizes.append(size)
    a=[r for r in frames if int(r['set'])==i]
    assert [int(r['frame']) for r in a]==list(range(146))
    assert sum(int(r['raw']) for r in a)==610000000
    sizes.append(sum(int(r['packed']) for r in a))
    print('class',i,*sizes,'change vs 1064 / Zstd 4',*[sizes[2]-v for v in sizes[:2]])
    total=[x+y for x,y in zip(total,sizes)]
assert total==[1533264085,1487260515,1485577655]
print('total',*total,'change vs 1064 / Zstd 4',*[total[2]-v for v in total[:2]])
records=read('silesia.csv')
for w in ('1','20'):
    def result(run,label):
        r,=[r for r in records if (r['threads'],r['run'],r['codec'])==(w,str(run),label)]
        return r
    ref=result(1177,'checked hybrid 548')
    size=result(1080,'zstd 1.6.0 -4')
    speed=result(948,'zstd 1.6.0 -1')
    print('1177 only',w,'fewer bytes needed',int(ref['bytes'])-int(size['bytes'])+1,
          'speed gaps %',*[round(100*(float(speed[k])/float(ref[k])-1),3)
                            for k in ('compression_MB_s','decompression_MB_s')])
