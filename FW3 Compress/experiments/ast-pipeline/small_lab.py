"""Standalone 4 KiB study. Runs only AST in a newly created scratch directory."""
from hashlib import sha256
from pathlib import Path
import csv, random, shutil, struct, subprocess, sys, tempfile, time

exe=Path(sys.argv[1]).resolve()
kind=sys.argv[2]
rng=random.Random(67890)
modes=['direct','stream','ram','solid','sorted','similar','adaptive']
if sys.argv[-1]=='--adaptive':
    modes=['adaptive']

def samples():
    if kind in ('versions','partial','front','middle','scattered'):
        # Deliberately favorable case: 500 bases, 24 revisions each.
        bases=[rng.randbytes(4096) for _ in range(500)]
        shared=b']'+rng.randbytes(1023) if kind=='scattered' else None
        for i in range(12000):
            if kind=='partial' and i%2:yield rng.randbytes(4096)
            elif kind=='scattered' and i%2:yield shared+rng.randbytes(3072)
            else:
                p={'front':0,'middle':1920}.get(kind,3840)
                base=bases[i%500]
                yield base[:p]+rng.randbytes(256)+base[p+256:]
    elif kind=='real':
        data=Path(sys.argv[3]).read_bytes()
        if sha256(data).hexdigest()!='549254ee19a23768f8632b8ba3a76bdc934c6958cfc47112db07e61c6f7bd31a':
            raise ValueError('wrong corpus')
        blocks=[]
        pos=0
        while pos<len(data):
            n=int.from_bytes(data[pos:pos+4],'little')
            pos+=4
            blocks.extend(range(pos,pos+n-4095,4096))
            pos+=n
        rng.shuffle(blocks)
        seen=set()
        for start in blocks:
            block=data[start:start+4096]
            digest=sha256(block).digest()
            if digest in seen:continue
            seen.add(digest)
            yield block
            if len(seen)==12000:return
    elif kind=='mixed':
        for i in range(12000):
            if i%4==0:yield rng.randbytes(4096)
            elif i%4==1:yield b''.join(struct.pack('<I',j+i) for j in range(1024))
            else:yield b''.join(f'sample {i} event {j} key={rng.getrandbits(40):010x} size=4096 status=ok\n'.encode() for j in range(110))[:4096]
    else:raise ValueError(kind)

def run(op,mode):
    start=time.perf_counter()
    p=subprocess.run([exe,op,mode],cwd=root,timeout=90,check=True,stdout=subprocess.PIPE,text=True)
    return round((time.perf_counter()-start)*1000,3),p.stdout.strip()

if sys.argv[-1]=='--pages':
    with tempfile.TemporaryDirectory(dir=Path.cwd()) as work:
        sample=Path(work)/'samples.dat'
        with sample.open('xb') as f:
            for block in samples():f.write(block)
        with open(kind+'-pages.csv','x') as log:
            subprocess.run([exe,sample],stdout=log,check=True,timeout=120)
    sys.exit(0)

suffix='-adaptive.csv' if modes==['adaptive'] else '-small.csv'
with open(kind+suffix,'x',newline='') as f,tempfile.TemporaryDirectory(dir=Path.cwd()) as work:
    root=Path(work)
    for j in range(32):(root/'corpus'/str(j)).mkdir(parents=True)
    truth={}
    for i,block in enumerate(samples()):
        if len(block)!=4096:raise ValueError('length')
        key=Path(str(i%32))/str(i)
        (root/'corpus'/key).write_bytes(block)
        truth[key]=sha256(block).digest()
    if len(truth)!=12000:raise ValueError('count')
    log=csv.writer(f)
    log.writerow(['trial','mode','bytes','pack_ms','detail','unpack_ms'])
    archive=root/'trial.bin'
    for i in range(4):
        for m in modes[i:]+modes[:i]:
            ms,detail=run('pack',m)
            size=archive.stat().st_size
            restore=''
            if i==3:
                restore,_=run('unpack',m)
                out=root/'out/corpus'
                restored={p.relative_to(out):sha256(p.read_bytes()).digest() for p in out.rglob('*') if p.is_file()}
                if truth!=restored:raise ValueError('restoration mismatch')
                shutil.rmtree(root/'out')
            row=[i,m,size,ms,detail,restore]
            log.writerow(row)
            f.flush()
            print(*row,flush=True)
            archive.unlink()

