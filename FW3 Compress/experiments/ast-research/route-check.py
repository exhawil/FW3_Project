import csv,sys
from pathlib import Path
from statistics import median
path=Path(sys.argv[1])
def rows(p):
    with p.open(encoding='utf-8-sig') as f:return list(csv.DictReader(f))
if len(sys.argv)>2:
    lines=[]
    for line in Path(sys.argv[2]).read_text(encoding='utf-8-sig').splitlines():
        if line.startswith('group,'):s=int(line[6:8])
        elif line.startswith('layout,'):
            if not lines:lines.append('set,'+line+',slot,command,tables,stream,compact,literal,visited,sections,commands,residual')
        elif line.startswith('meter,'):
            lines[at]+=line[5:];at+=1
        elif ',e,' in line:
            if line.split(',')[5]=='0':at=len(lines)
            lines.append(str(s)+','+line)
        else:assert ',d,' in line
    with path.open('w',encoding='ascii') as f:f.write('\n'.join(lines)+'\n')
base=rows(path.with_name('1758.csv'))
data=rows(path)
assert len(data)==3212
it=iter(data)
for s in (1,2):
    for layout,count,width in (('single',3,1),('parallel',6,20)):
        measured=[]
        for t in range(-1,count):
            sums=[0]*6
            busy=0
            ends=[0]*width
            for i in range(146):
                a=base[146*(s-1)+i]
                r=next(it)
                assert (r['layout'],int(r['trial']),r['op'])==(layout,t,'e')
                assert all(r[k]==a[k] for k in ('set','frame','raw','packed'))
                times=[int(r[k])/1e6 for k in ('slot','command','tables','stream','compact','literal')]
                assert min(times)>=0 and times[2]+times[3]<=times[1]+1e-6 and times[5]<=times[4]
                duration=float(r['stop'])-float(r['start'])
                assert sum(times[k] for k in (0,1,4))<=duration+0.001
                sums=[x+y for x,y in zip(sums,times)]
                busy+=duration
                worker=int(r['worker'])
                ends[worker]=max(ends[worker],float(r['stop']))
                if layout=='single' and t==0:
                    a.update({k:r[k] for k in ('visited','sections','commands','residual')})
                elif t>=0:assert all(a[k]==r[k] for k in ('visited','sections','commands','residual'))
            if t>=0:
                wall=float(r['wall'])
                assert wall>=max(ends)
                measured.append([wall,busy,*[100*z/busy for z in sums],100*busy/(width*wall),max(ends)-median(ends)])
        print(s,layout,*[round(median(v),3) for v in zip(*measured)])
    print(s,*[sum(int(a[k]) for a in base if int(a['set'])==s) for k in ('visited','sections','commands','residual')])
