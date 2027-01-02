from pathlib import Path
import ctypes as C, random, zlib, lzma, struct, sys
if not __debug__: raise RuntimeError('Run with assertions enabled')
lib=C.CDLL(str(Path('bits.dll').resolve()))
T=65536
wide=C.create_string_buffer(T*3)
back=C.create_string_buffer(T)
def test(s,w,p):
    n=lib.insert4(s,len(s),w,p,wide,len(wide))
    assert n>0
    y=wide.raw[:n]
    assert lib.remove4(y,n-1,w,p,back,len(s))<0
    assert lib.remove4(y,n+1,w,p,back,len(s))<0
    assert lib.remove4(y,n,w,p,back,len(s))==0 and back.raw[:len(s)]==s
    return y
rng=random.Random(7094)
for w in (3,7,8,15,64,65,4097,39653,79119,524288):
    for n in (1,3,17,65535,65536):
        for p in (0,1,w-1):
            test(rng.randbytes(n),w,p)
assert lib.remove4(b'\xff\xff\xff',3,3,0,back,1)<0
print('150 CPU round trips, malformed lengths and nonzero padding rejected')
def read_tile(group,offset):
    src=Path('../AST948Bench1231/Baseline')/group
    out=b''
    for f in sorted(src.iterdir()):
        size=f.stat().st_size
        if size<=offset: offset-=size;continue
        with f.open('rb') as h:
            h.seek(offset);out+=h.read(T-len(out))
        if len(out)==T:return out
        offset=0
    raise ValueError('truncated')
def compare(x,w,p,label):
    y=test(x,w,p)
    row=[label,len(x),len(y)]
    for enc,dec in [(lambda s:zlib.compress(s,6),zlib.decompress),(lambda s:lzma.compress(s,preset=6),lzma.decompress)]:
        h=struct.pack('<IIII',w,p,len(x),zlib.crc32(x))
        record=h+enc(y)
        w,p,n,crc=struct.unpack('<IIII',record[:16])
        v=dec(record[16:])
        assert lib.remove4(v,len(v),w,p,back,n)==0 and back.raw[:n]==x and zlib.crc32(x)==crc
        row.extend((len(enc(x)),len(record)))
    print(*row)
compare(read_tile('01-easy',671*T),8,4,'easy')
compare(read_tile('02-medium',5*(64<<20)+333*T),4,0,'medium')
rng=random.Random(8801)
for w in [173,1577,8099,23711,39653,51577,79119]:
    v=rng.getrandbits(w)
    x=sum(v<<i for i in range(0,T*8,w))%(1<<(T*8))
    compare(x.to_bytes(T,'little'),w,0,w)
