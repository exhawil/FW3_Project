from pathlib import Path
import sys
p=Path(sys.argv[1])
f=p/'scout.inc'
s=f.read_text()
old='        const bool recent=r0<=pos+2-lower && U32(x>>16)==MEM_read32(p+2-r0);'
assert s.count(old)==1
s=s.replace(old,"""        U64 diff=1;
        bool recent;
        if constexpr(initial && experiment==650){
            if(r0<=pos+2-lower)diff=MEM_readLE64(p+2)^MEM_readLE64(p+2-r0);
            recent=U32(diff)==0;
        }else recent=r0<=pos+2-lower && U32(x>>16)==MEM_read32(p+2-r0);""")
a="""        if(recent){"""
b="""        if(recent){
            if constexpr(initial && experiment==650){
                if((((left^l)>>22)==0) & (diff!=0)){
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
s=s.replace(a,b)
old='            stop=extend(q+4,r0);'
assert s.count(old)==1
s=s.replace(old,"""            if constexpr(initial && experiment==650){
                stop=diff?q+(std::countr_zero(diff)>>3):extend(q+8,r0);
            }else stop=extend(q+4,r0);""")
f.write_bytes(s.encode())
