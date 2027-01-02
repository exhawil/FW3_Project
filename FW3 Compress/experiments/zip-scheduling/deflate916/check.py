import sys, pathlib, tempfile, zipfile, subprocess, random, struct
P=pathlib.Path
base,candidate=map(lambda x:P(x).resolve(),sys.argv[1:3])
r=random.Random(913)
with tempfile.TemporaryDirectory(dir=candidate.parent) as tmp:
 root=P(tmp)
 src=root/'samples'
 src.mkdir()
 samples=[]
 for i in range(1,132):
  block=r.randbytes(i)
  n=32768+r.randrange(-258,259)
  samples.append((block*(n//i+1))[:n]+r.randbytes(16))
 for n in [0,1,3,4,5,11,12,15,16,19,20,27,28,257,258,259,16384,32768,65535,65536,65537,1048576,2097151,2097152,2097153]:
  samples.extend([r.randbytes(n),bytes(n)])
 for i in range(64):
  x=bytearray(r.randbytes(2**16))
  for j in range(70):
   start=r.randrange(0,64000)
   step=r.randrange(1,300)
   x[start:start+step]=x[start+1:start+1+step]
  samples.append(x)
 for i in range(10):
  q=r.randbytes(32768)
  samples.append(q*33+r.randbytes(i))
 samples.append((r.randbytes(19)*9000+r.randbytes(98000))*132)
 for i,b in enumerate(samples): (src/str(i)).write_bytes(b)
 def pack(exe,name,threads):
  dest=root/(name+'.zip')
  subprocess.run([exe,'compress',src,'--output',dest,'--threads',str(threads)],check=True,stdout=subprocess.DEVNULL)
  result={}
  raw=dest.read_bytes()
  with zipfile.ZipFile(dest) as f:
   for e in f.infolist():
    if e.is_dir(): continue
    k=int(e.filename.split('/')[-1])
    assert f.read(e)==samples[k]
    i=e.header_offset
    off=i+30+sum(struct.unpack_from('<HH',raw,i+26))
    result[k]=(e.compress_type,raw[off:off+e.compress_size])
   assert len(result)==len(samples)
  return result
 for t in [1,20]:
  a=pack(base,'base'+str(t),t)
  b=pack(candidate,'new'+str(t),t)
  print(t,len(samples),sum(map(len,samples)), 'different payloads',sum(a[i]!=b[i] for i in a))
  assert a==b
