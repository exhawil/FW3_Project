from pathlib import Path
import hashlib,struct,sys
d=Path(sys.argv[1])
r=d/'r144/repro'
def digest(f,code=False):
 b=f.read_bytes()
 if code:
  i=b.index(b'.text\0')
  n,a=struct.unpack_from('<II',b,i+16)
  b=b[a:a+n]
 return hashlib.sha256(b).hexdigest()
for k in range(282,int(sys.argv[2])+1):
 stage=d/f'Gen3D{k}'
 for row in (stage/'list.txt').read_text().splitlines():
  sha,name=row.split(' ',1)
  f=stage/name
  assert digest(f)==sha.lower()
  if name=='run.cmd':
   assert f.read_text()==(Path(__file__).parent/f'D{k}.cmd').read_text()
  if not name.endswith('.exe'):continue
  text=digest(f,True)
  arm=f.stem[-3:]
  if arm in ['140','148','149']:assert text==digest(r/f'v{arm}'/name,True),name
  print(k,name,sha.lower(),text)
