from pathlib import Path
import sys
f=Path(sys.argv[1])/'scout.inc'
s=f.read_text()
a="""        }else{
#ifdef MISS_AUDIT
            trace.fail();"""
b="""        }else{
            if constexpr(initial && experiment!=420){
                if(r0<=pos+1-lower && U32(x>>8)==MEM_read32(p+1-r0)){
                    start=p+1;stop=p+5;distance=r0;
                    return true;
                }
            }
#ifdef MISS_AUDIT
            trace.fail();"""
assert s.count(a)==1
f.write_bytes(s.replace(a,b).encode())
