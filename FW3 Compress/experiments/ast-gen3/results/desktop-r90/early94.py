from pathlib import Path
import sys
p=Path(sys.argv[1])
f=p/'scout.inc'
s=f.read_text()
a="""        if(recent){"""
b="""        if(recent){
            if constexpr(initial && experiment==650){
                if((((left^l)>>22)==0) & (MEM_read32(p+6)!=MEM_read32(p+6-r0))){
                    const BYTE* src0=frame+(position(left)-1);
                    if(((MEM_readLE64(src0)^x) | (MEM_read32(src0+8)^MEM_read32(p+8)))==0){
                        start=p;distance=U32(p-src0);
                        stop=extend(p+12,distance);
                        r2=r1;r1=r0;r0=distance;
                        return true;
                    }
                }
            }"""
assert s.count(a)==1
f.write_bytes(s.replace(a,b).encode())
