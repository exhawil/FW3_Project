from pathlib import Path
import hashlib,struct,sys
d=Path(sys.argv[1])
r=d/'r135/repro'
def digest(f,code=False):
 b=f.read_bytes()
 if code:
  i=b.index(b'.text\0')
  n,a=struct.unpack_from('<II',b,i+16)
  b=b[a:a+n]
 return hashlib.sha256(b).hexdigest()
paths={'resident.exe':'test/resident.exe','mem134.exe':'mem134.exe','mem137.exe':'mem137.exe',
       'mem140.exe':'mem140.exe','match.exe':'match.exe','safety.exe':'test/safety.exe',
       'encode-check.exe':'v140/encode-check.exe'}
for k in (134,138,139):paths[f'test{k}.exe']=f'v{k}/variant.exe'
for k in (271,272,273,274,275,276):
 stage=d/f'Gen3D{k}'
 for row in (stage/'list.txt').read_text().splitlines():
  hash,name=row.split(' ',1)
  f=stage/name
  assert digest(f)==hash.lower()
  if name not in paths:continue
  text=digest(f,True)
  if k!=274:assert text==digest(r/paths[name],True),name
  print(k,name,hash.lower(),text)
