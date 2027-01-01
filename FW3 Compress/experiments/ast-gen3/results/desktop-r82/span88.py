from pathlib import Path
import sys
f=Path(sys.argv[1])/'scout.inc'
s=f.read_text()
a='''            if(q-r0>first && q[-1]==(q-r0)[-1])--q;'''
b='''            if constexpr(initial || experiment!=650){
                if(q-r0>first && q[-1]==(q-r0)[-1])--q;
            }else if(r0<=pos-lower){
                // Keep the largest matching suffix of the two skipped bytes.
                const U32 v=U32((x^MEM_readLE16(p-r0))&65535);
                q=p+U32(v!=0)+U32(v>255);
            }else if(q-r0>first && q[-1]==(q-r0)[-1])--q;'''
assert s.count(a)==1
f.write_bytes(s.replace(a,b).encode())
