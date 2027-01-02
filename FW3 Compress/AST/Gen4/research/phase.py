from test import *
# Fixed stratified offsets for the follow-up phase comparison.
import lzma
def aligned():
    for name in ('01-easy','02-medium','03-hard','04-random','silesia'):
        if name=='silesia':
            files=[root/'silesia.tar']
        else:
            files=sorted((root/'Baseline'/name).iterdir())
        total=sum(f.stat().st_size for f in files)
        chunks=[]
        for i in range(32):
            off=((4*i+1)*total//128//T)*T
            x=b''
            for f in files:
                n=f.stat().st_size
                if off>=n:off-=n;continue
                with f.open('rb') as stream:
                    stream.seek(off);x+=stream.read(T-len(x))
                off=0
                if len(x)==T:break
            assert len(x)==T
            chunks.append(x)
        scan(b''.join(chunks))
        sums=[0,0,0,0,0]
        for i,x in enumerate(chunks):
            baseline=lzma.compress(x,preset=6)
            assert lzma.decompress(baseline)==x
            best=len(baseline);winner=0
            for p in range(1,8):
                y=insert(x,8,p)
                assert len(y)==T+1
                rec=struct.pack('<IIII',8,p,T,zlib.crc32(x))+lzma.compress(y,preset=6)
                if len(rec)<best:
                    w,k,n,crc=struct.unpack('<IIII',rec[:16])
                    restored=restore(lzma.decompress(rec[16:]),w,k,n)
                    assert x==restored and zlib.crc32(restored)==crc
                    best=len(rec);winner=p
            sums[0]+=len(baseline);sums[1]+=best;sums[2]+=bool(winner)
            sums[3]=max(sums[3],len(baseline)-best)
            sums[4]+=len(baseline)-best>len(baseline)*.1
        print('phase',name,*sums,flush=True)
long_test()
aligned()
print('PASS')