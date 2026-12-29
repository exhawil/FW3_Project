"""Compare AST measurements with the frozen local reference. Runs no codecs."""
from pathlib import Path
from statistics import median
import csv, sys

def read(path):
    data={}
    with open(path,newline='') as stream:
        for r in csv.DictReader(stream):
            key=(r['codec'],int(r['threads']))
            trial=int(r['trial'])
            group=data.setdefault(key,{})
            if trial in group:
                raise ValueError("duplicate trial")
            group[trial]=(int(r['bytes']),float(r['pack_ms']),float(r['unpack_ms']))
    for key,group in data.items():
        if sorted(group)!=[0,1,2,3] or len({v[0] for v in group.values()})!=1:
            raise ValueError(key)
        data[key]=tuple(map(median,zip(*(group[i] for i in (1,2,3)))))
    return data

root=Path(__file__).resolve().parent
ref=read(root/'reference.csv')
current=read(Path(sys.argv[1]) if len(sys.argv)>1 else root/'ast.csv')
for threads in (1,20):
    candidates=['lz4','match','zstd1','zstd3']
    print(f'\n{threads} threads')
    print('| Role | Codec | Bytes | Pack ms | Restore ms |')
    print('| --- | --- | ---: | ---: | ---: |')
    def show(role,name):
        size,a,b=(current if name=='ast' else ref)[name,threads]
        print(f'| {role} | {name} | {size:,} | {a:,.3f} | {b:,.3f} |')
    show('Standard','zip173')
    for label,col in [('Pack',1),('Size',0),('Restore',2)]:
        show(label,min(candidates,key=lambda name:ref[name,threads][col]))
    show('AST','ast')
