from pathlib import Path
import sys
p=Path(sys.argv[1])/'scout.inc'
s=p.read_text()
a='''                if(U32(window)==0){
                    start=p+1;stop=p+5;distance=r0;'''
b='''                if((U32(window)&0xffffff)==0){
                    start=p+1;stop=p+4+(BYTE(window>>24)==0);distance=r0;
                    return true;
                }
                if((U32(window)&0xffffff00)==0){
                    start=p+2;stop=p+5;distance=r0;'''
assert s.count(a)==1
p.write_bytes(s.replace(a,b).encode())
