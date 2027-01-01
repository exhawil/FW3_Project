import csv,sys
from pathlib import Path
from statistics import median

path=Path(sys.argv[1])
def read(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
if len(sys.argv)>2:
    lines=[]
    for line in Path(sys.argv[2]).read_text(encoding='utf-8-sig').splitlines():
        if line.startswith('group,'):section=int(line[6:8])
        elif line.startswith('layout,'):
            if not lines:lines.append('set,'+line)
            else:assert lines[0]=='set,'+line
        else:lines.append(str(section)+','+line)
    path.write_text('\n'.join(lines)+'\n',encoding='ascii')
base=read(path.with_name('1765.csv'))
data=read(path)
assert len(data)==2*13*3*2*146
it=iter(data)
perms=((0,1,2),(1,2,0),(2,0,1),(2,1,0),(0,2,1),(1,0,2))
for s in (1,2):
    runs={}
    cpus={}
    for t in range(-1,12):
        for m in perms[0 if t<0 else t if t<6 else 11-t]:
            for op in ('e','d'):
                a=[next(it) for i in range(146)]
                for i,r in enumerate(a):
                    ref=base[146*(s-1)+i]
                    assert (r['set'],r['frame'],r['raw'],r['packed'])==tuple(ref[k] for k in ('set','frame','raw','packed'))
                    assert r['layout']=='parallel' and r['op']==op
                    assert (int(r['trial']),int(r['mode']))==(t,m)
                    w=int(r['worker'])
                    assert 0<=w<20 and int(r['cycles'])>0
                    assert r['cpu']==r['end_cpu']
                    assert cpus.setdefault(w,(r['cpu'],r['eff']))==(r['cpu'],r['eff'])
                    code=1818 if op=='d' or not m else 1836 if r['eff']=='0' else 1835 if m==1 else 1818
                    if path.stem=='1856':
                        code=1818 if op=='d' or not m else 187 if m==2 and r['eff']=='0' else 139
                    assert int(r['codec'])==code
                assert len({r['wall'] for r in a})==1
                # FIFO warmup may finish before every worker receives a
                # frame. Only scored rounds need twenty finish times.
                if t<0:continue
                last=[max(float(r['stop']) for r in a if int(r['worker'])==w) for w in range(20)]
                runs[op,t,m]=(float(a[0]['wall']),sum(int(r['cycles']) for r in a)/1e6,
                              max(last)-median(last),sum(r['eff']=='0' for r in a))
    assert len({c for c,e in cpus.values()})==20
    assert sum(e=='0' for c,e in cpus.values())==8
    for op in ('e','d'):
        for k in range(4):
            v=[[runs[op,t,m][k] for m in range(3)] for t in range(12)]
            metrics=[]
            for m,b in ((1,0),(2,0),(2,1)):
                d=[100*(a[m]/a[b]-1) for a in v]
                metrics.extend([round(median(d),3),sum(x<0 for x in d)])
            print(s,op,('ms','Mcycles','tail','E frames')[k],*[round(median(a),3) for a in zip(*v)],*metrics)
print('restores',len(data)//2)
