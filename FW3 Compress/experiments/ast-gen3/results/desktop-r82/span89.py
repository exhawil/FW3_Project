from pathlib import Path
import sys
f=Path(sys.argv[1])/'scout.inc'
s=f.read_text()
a='''            if(q-r0>first && q[-1]==(q-r0)[-1])--q;'''
b='''            if(q-r0>first && q[-1]==(q-r0)[-1]){
                --q;
                if constexpr(!initial && experiment==650){
                    if(q-r0>first)q-=U32(q[-1]==(q-r0)[-1]);
                }
            }'''
assert s.count(a)==1
f.write_bytes(s.replace(a,b).encode())
