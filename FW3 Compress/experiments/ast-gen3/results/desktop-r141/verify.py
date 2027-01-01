from pathlib import Path
import hashlib,struct,sys
d=Path(sys.argv[1])
r=d/'r141/repro'
def digest(f,code=False):
 b=f.read_bytes()
 if code:
  i=b.index(b'.text\0')
  n,a=struct.unpack_from('<II',b,i+16)
  b=b[a:a+n]
 return hashlib.sha256(b).hexdigest()
paths={'match.exe':'match.exe','match1125.exe':'match1125.exe'}
for k in (134,141,142,143):paths[f'test{k}.exe']=f'v{k}/variant.exe'
for k in range(277,int(sys.argv[2])+1):
 stage=d/f'Gen3D{k}'
 for row in (stage/'list.txt').read_text().splitlines():
  hash,name=row.split(' ',1)
  f=stage/name
  assert digest(f)==hash.lower()
  if name not in paths:continue
  text=digest(f,True)
  assert text==digest(r/paths[name],True),name
  print(k,name,hash.lower(),text)
