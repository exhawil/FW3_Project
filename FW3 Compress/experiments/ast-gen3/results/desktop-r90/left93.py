from pathlib import Path
import sys
p=Path(sys.argv[1])
f=p/'scout.inc'
s=f.read_text()
a="""            start=q;
#ifdef MISS_AUDIT"""
b="""            if constexpr(initial && experiment==650){
                // A recent match ends at +6 or later. Both sides have 12 bytes.
                if((stop-p<=9) & (((left^l)>>22)==0)){
                    auto source=frame+(position(left)-1);
                    if(((MEM_readLE64(source)^x) | (MEM_read32(source+8)^MEM_read32(p+8)))==0){
                        distance=U32(p-source);
                        start=p;stop=extend(p+12,distance);
                        r2=r1;r1=r0;r0=distance;
                        return true;
                    }
                }
            }
            start=q;
#ifdef MISS_AUDIT"""
assert s.count(a)==1
f.write_bytes(s.replace(a,b).encode())
