import ctypes as c, sys, random, zlib
from pathlib import Path
rng=random.Random(924)
libs=[c.CDLL(str(Path(arg).resolve())) for arg in sys.argv[1:]]
assert len(libs)>=2
P,S,I=c.c_void_p,c.c_size_t,c.c_int
for lib in libs:
    lib.libdeflate_alloc_compressor.argtypes=[I]
    lib.libdeflate_alloc_compressor.restype=P
    lib.libdeflate_free_compressor.argtypes=[P]
    lib.libdeflate_free_compressor.restype=None
    lib.fw3_deflate_chunk.argtypes=[P,P,S,S,I,P,S]
    lib.fw3_deflate_chunk.restype=S
def trial(data,h,level=1):
    n=len(data)-h
    buf=c.create_string_buffer(data)
    cap=n+n//8+4096
    ref=None
    for lib in libs:
        ctx=lib.libdeflate_alloc_compressor(level)
        assert ctx
        try:
            out=c.create_string_buffer(cap+32)
            size=lib.fw3_deflate_chunk(ctx,c.byref(buf,h),n,h,1,out,cap)
            assert 0<size<=cap
            raw=out.raw[:size]
            if ref is None:
                ref=raw
                d=zlib.decompressobj(-15,zdict=data[:h])
                assert d.decompress(raw)+d.flush()==data[h:] and d.eof
            assert ref==raw,(n,h,level)
            if n<200000:
                end=size-1
                c.memset(out,0x55,cap+32)
                assert lib.fw3_deflate_chunk(ctx,c.byref(buf,h),n,h,1,out,end)==0
                assert out.raw[end:]==b'U'*(cap+32-end)
        finally:
            lib.libdeflate_free_compressor(ctx)
count=0
for n in (55,256,257,258,32768,65534,65535,65536,65537,65793,131072,2097152,16777214,16777215):
    for h in (0,1,32768):
        for k in (1,2,3,23,32767,32768,n+h):
            if n>2097152 and k not in (23,n+h):continue
            block=rng.randbytes(k)
            trial((block*((n+h)//k+1))[:n+h],h)
            count+=1
for level in range(1,10):
    for n in (120,4000,65536,130000):
        trial(rng.randbytes(n//2)+b'test'*(n//8),0,level)
        count+=1
print('pass',count)