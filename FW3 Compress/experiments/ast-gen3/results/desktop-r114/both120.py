from pathlib import Path
import sys
p=Path(sys.argv[1])/'scout.inc'
s=p.read_text()
def sub(a,b):
    global s
    assert s.count(a)==1
    s=s.replace(a,b)
sub('recent=U32(diff)==0;', '''const bool empty=(((left^l)>>22)!=0) & (((right^r)>>22)!=0);
            const bool shortHit=((U32(window)&0xffffff)==0) | ((U32(window)&0xffffff00)==0);
            recent=(U32(diff)==0) | (empty & shortHit);''')
a=s.index('            // Both table slots missed.')
b=s.index('#ifdef MISS_AUDIT',a)
s=s[:a]+s[b:]
p.write_bytes(s.encode())
