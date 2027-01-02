import pathlib as p,subprocess as sp,zipfile,struct,sys,tempfile
exe=p.Path(sys.argv[1]).resolve()
def run(*args,ok=True):
 r=sp.run([exe,*args],capture_output=True,timeout=60)
 assert (r.returncode==0)==ok,(args,r.stderr)
 return r
with tempfile.TemporaryDirectory(dir=exe.parent) as tmp:
 root=p.Path(tmp)
 src=root/'input'
 src.mkdir()
 for i in range(540):
  (src/str(i)).write_bytes(bytes([i%255])*(i*97%65537))
 (src/'large').write_bytes(b'abcdefgh'*9_000_000)
 (src/'medium').write_bytes(b'12345'*500_000)
 for n in ['1','20']:
  a=root/(n+'.zip')
  run('compress',src,'--output',a,'--threads',n)
  with zipfile.ZipFile(a) as z:
   for f in src.iterdir(): assert z.read('input/'+f.name)==f.read_bytes()
   item=z.getinfo('input/large')
   assert b'FWI1' in item.extra
  out=root/('out'+n)
  run('extract',a,'--output',out,'--threads',n)
  for f in src.iterdir(): assert (out/'input'/f.name).read_bytes()==f.read_bytes()
  print('ZIP and Python verified',n)
 (out/'input'/'17').write_bytes(b'keep')
 run('extract',a,'--output',out,'--on-conflict','skip')
 assert (out/'input'/'17').read_bytes()==b'keep'
 run('extract',a,'--output',out,'--on-conflict','fail',ok=False)
 assert (out/'input'/'17').read_bytes()==b'keep'
 print('skip/fail preserved')
 for name in ('large','23'):
  with zipfile.ZipFile(a) as z: item=z.getinfo('input/'+name)
  buf=bytearray(a.read_bytes())
  i=item.header_offset
  off=i+30+sum(struct.unpack_from('<HH',buf,i+26))
  buf[off+item.compress_size//2]^=127
  bad=root/('bad'+name+'.zip')
  bad.write_bytes(buf)
  dest=root/('bad'+name)
  r=run('extract',bad,'--output',dest,'--threads','20',ok=False)
  assert not (dest/'input'/name).exists()
  for f in dest.rglob('*'):
   if f.is_file(): assert f.read_bytes()==(src/f.name).read_bytes()
  print('corrupt rejected',name,r.returncode)
 import time
 stop=root/'stop'
 proc=sp.Popen([exe,'extract',a,'--output',stop,'--threads','20'],stdout=sp.DEVNULL)
 try:
  until=time.monotonic()+20
  while proc.poll() is None and time.monotonic()<until:
   if any((stop/'input'/str(i)).exists() for i in (539,538,537)):
    proc.kill()
    break
 finally:
  if proc.poll() is None: proc.kill()
  proc.wait()
 assert proc.returncode!=0
 time.sleep(1)
 files=[f for f in stop.rglob('*') if f.is_file()]
 for f in files:
  if f.name.startswith('.fw3tmp-'): continue
  assert f.read_bytes()==(src/f.name).read_bytes()
 print('interrupted, final names:',[f.name for f in files if not f.name.startswith('.fw3tmp-')][:4], 'temp count',sum(f.name.startswith('.fw3tmp-') for f in files))
 run('extract',a,'--output',stop,'--threads','20','--on-conflict','overwrite')
 for f in src.iterdir(): assert (stop/'input'/f.name).read_bytes()==f.read_bytes()
 assert not list(stop.rglob('.fw3tmp-*'))
 print('restart passed')
