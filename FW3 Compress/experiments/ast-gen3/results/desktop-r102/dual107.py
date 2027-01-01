from pathlib import Path
import sys
f=Path(sys.argv[1])/'scout.inc'
s=f.read_text()
a="""        }else{
#ifdef MISS_AUDIT
            trace.fail();"""
b="""        }else{
            if constexpr(initial && experiment!=420){
                if(U32(window)==0){
                    start=p+1;stop=p+5;distance=r0;
                    return true;
                }
            }
#ifdef MISS_AUDIT
            trace.fail();"""
assert s.count(a)==1
s=s.replace(a,b)
i=s.index('        U64 diff=1;')
j=s.index('#ifdef MISS_VARIANTS',i)
s=s[:i]+"""        U64 window=~U64(0);
        U64 diff=1;
        bool recent;
        if constexpr(initial && experiment!=420){
            if(r0<=pos+1-lower){
                window=MEM_readLE64(p+1)^MEM_readLE64(p+1-r0);
            }else if(r0==pos+2-lower){
                window=((MEM_readLE64(p+2)^MEM_readLE64(p+2-r0))<<8)|1;
            }
            diff=window>>8;
            recent=U32(diff)==0;
        }else recent=r0<=pos+2-lower && U32(x>>16)==MEM_read32(p+2-r0);
"""+s[j:]
s=s.replace('if((((left^l)>>22)==0) & (diff!=0)){','if(((left^l)>>22)==0 && (diff!=0 || p[9]!=(p+9-r0)[0])){')
s=s.replace('if constexpr(initial && experiment==650){\n                stop=diff?', 'if constexpr(initial && experiment!=420){\n                stop=diff?').replace(':extend(q+8,r0);',':extend(q+7,r0);')
s=s.replace('if constexpr(initial || experiment!=650){','if constexpr(initial && experiment!=420){\n                q-=BYTE(window)==0;\n            }else if constexpr(initial || experiment!=650){')
f.write_bytes(s.encode())
