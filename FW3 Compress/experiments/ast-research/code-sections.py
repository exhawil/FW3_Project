"""Inspect final linked code sections without running any codec."""
import csv, hashlib, struct, sys
from pathlib import Path
out=csv.writer(sys.stdout,lineterminator='\n')
out.writerow(['engine','fileBytes','fileHash','textBytes','textHash'])
for engine in (1911,1920,1928,1929):
    b=(Path(sys.argv[1])/f'duo{engine}.dll').read_bytes()
    pe=struct.unpack_from('<I',b,60)[0]
    assert b[pe:pe+4]==b'PE\x00\x00'
    n=struct.unpack_from('<H',b,pe+6)[0]
    start=pe+24+struct.unpack_from('<H',b,pe+20)[0]
    h,=[s for s in range(start,start+n*40,40) if b[s:s+8].rstrip(b'\0')==b'.text']
    length,va,stored,offset=struct.unpack_from('<IIII',b,h+8)
    assert 0<length<=stored and offset+stored<=len(b)
    out.writerow([engine,len(b),hashlib.sha256(b).hexdigest(),length,
                  hashlib.sha256(b[offset:offset+length]).hexdigest()])
