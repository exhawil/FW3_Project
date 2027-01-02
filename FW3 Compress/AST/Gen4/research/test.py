if not __debug__:raise RuntimeError("Assertions required")
import ctypes as C, struct, random, zlib, time, math, sys
from pathlib import Path
T=65536
M=64<<20
root=Path('../AST948Bench1231')
dll=C.CDLL(str(Path('scan.dll').resolve()))
assert dll.init4()==0
F=C.c_float
class Score(C.Structure):
    _fields_=[('bias',F),('lag',F),('rank',F),('phase',C.c_uint)]
buf=(Score*(62*1024))()
ms=(F*2)()
nearest=(C.c_uint*(1024*256))()
from collections import Counter
wide=C.create_string_buffer(3*T)
back=C.create_string_buffer(T)
def scan(data):
    begin=time.perf_counter()
    assert dll.run4(data,len(data),buf,ms,nearest)==0
    elapsed=(time.perf_counter()-begin)*1e3
    return [ms[0],ms[1],elapsed]
def insert(data,w,p):
    size=dll.insert4(data,len(data),w,p,wide,len(wide))
    assert size>0
    return wide.raw[:size]
def restore(x,w,p,n):
    assert dll.remove4(x,len(x),w,p,back,n)==0
    return back.raw[:n]
def rank(tile):
    rows=buf[62*tile:62*(tile+1)]
    avg=sum(r.rank for r in rows)/62
    return sorted([(r.rank-avg,w,r.phase) for w,r in enumerate(rows,3)],reverse=True)
def probe(data,choices):
    # Both sides use one independent zlib stream per tile. Charge the
    # insertion candidate a 16-byte header including original size and CRC.
    raw=zlib.compress(data,6)
    best=(len(raw),0,0,len(data))
    for w,p in sorted(choices):
        y=insert(data,w,p)
        if len(y)<=len(data):continue
        enc=zlib.compress(y,6)
        h=struct.pack('<IIII',w,p,len(data),zlib.crc32(data))
        if len(enc)+len(h)<best[0]:
            best=len(enc)+len(h),w,p,len(y)
            record=h+enc
    if best[1]:
        w,p,n,crc=struct.unpack('<IIII',record[:16])
        x=restore(zlib.decompress(record[16:]),w,p,n)
        assert zlib.crc32(x)==crc and x==data
    else:assert zlib.decompress(raw)==data
    return len(raw),*best
def choices(i):
    rows=rank(i)
    s={(w,p) for _,w,p in rows[:5]}
    for _,w,p in rows[:3]:
        s.add((w,0))
        s.add((w,(p+1)%w))
        s.add((w,(p-1)%w))
    s.update((8,j) for j in range(1,8))
    s.update(long_candidates(i))
    return s
def long_candidates(i):
    votes=Counter(v for v in nearest[i*256:i*256+256] if v!=4294967295)
    return {(w,0) for w,count in votes.most_common(4) if count>=2}
def trial(name,samples):
    scan(b''.join(samples))
    total=win=count=0
    top=[]
    for i,s in enumerate(samples):
        a,b,w,p,n=probe(s,choices(i))
        total+=a;win+=a-b;count+=bool(w)
        if w:top.append((a-b,i,w,p,a,n,b))
    print('gain',name,len(samples),total,win,count,max(top,default=None),flush=True)
def long_test():
    rng=random.Random(8801)
    samples=[]
    for w in [173,1577,8099,23711,39653,51577,79119]:
        value=rng.getrandbits(w)
        bits=0
        for j in range(0,T*8,w):bits|=value<<j
        samples.append((w,(bits% (1<<(8*T))).to_bytes(T,'little')))
    scan(b''.join(s for w,s in samples))
    for i,(w,s) in enumerate(samples):
        ch=long_candidates(i)
        a,b,q,r,n=probe(s,ch)
        print('sparse',w,w in [v for v,_ in ch],a,b,q,n,flush=True)
def check():
    rng=random.Random(404)
    for w in range(3,65):
        for p in range(w):
            s=rng.randbytes(317)
            y=insert(s,w,p)
            assert restore(y,w,p,len(s))==s
            pos=0;added=0
            for j in range(0,len(s)*8):
                if j and (j==p or (j-p)%w==0):
                    added+=(-(j+added))%8
                assert ((s[j//8]>>(j%8))&1)==((y[(j+added)//8]>>((j+added)%8))&1)
    print('inverses ok',flush=True)
    tests=[]
    for w in (7,9,11,13,15,17,21,23,25,29,31):
        for p in (0,w//2):
            v=0;bits=p;data=bytearray()
            while len(data)<T:
                v|=rng.getrandbits(min(w-1,8))<<bits;bits+=w
                while bits>=8:data.append(v&255);v>>=8;bits-=8
            tests.append((w,p,bytes(data[:T])))
    scan(b''.join(x[2] for x in tests))
    correct=wins=orig=gain=0
    for i,(w,p,s) in enumerate(tests):
        ch=choices(i)
        correct+=((w,p) in ch)
        a,b,q,r,n=probe(s,ch)
        orig+=a;gain+=a-b;wins+=bool(q)
        print('control',w,p,a,b,q,r,flush=True)
    print('controls',len(tests),correct,wins,orig,gain,flush=True)
def real():
    inputs=[]
    for i,name in enumerate(('01-easy','02-medium','03-hard','04-random')):
        folder=root/'Baseline'/name
        times=[0.,0.,0.]
        size=0;nt=0;signals=0
        samples=[]
        data=bytearray()
        for path in sorted(folder.iterdir()):
            with path.open('rb') as stream:
                while b:=stream.read(min(M-len(data),M)):
                    data.extend(b)
                    if len(data)==M:
                        x=bytes(data);data.clear()
                        t=scan(x)
                        for k in range(3):times[k]+=t[k]
                        for j in range(len(x)//T):
                            signals+=rank(j)[0][0]>.02;nt+=1
                        size+=len(x)
                        for j in (17,333,671,941):samples.append(x[j*T:(j+1)*T])
        if data:
            x=bytes(data);t=scan(x)
            for k in range(3):times[k]+=t[k]
            size+=len(x)
            for j in range(len(x)//T):signals+=rank(j)[0][0]>.02;nt+=1
        assert size==610000000
        print('scan',name,*[round(a,3) for a in times],round(size/times[2]/1000,1),signals,nt,flush=True)
        trial(name,samples)
    path=root/'silesia.tar'
    with path.open('rb') as f:
        samples=[]
        for i in range(64):
            f.seek(path.stat().st_size*i//64)
            samples.append(f.read(T))
    trial('holdout',samples)
    samples=[]
    with path.open('rb') as f:
        for i in range(64):
            f.seek(path.stat().st_size*(2*i+1)//128)
            samples.append(f.read(T))
    trial('unused',samples)
if __name__=='__main__':
    scan(bytes(T))
    long_test()
    check()
    real()
    print('PASS')
