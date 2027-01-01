from pathlib import Path
import sys
p=Path(sys.argv[1])/'scout.inc'
s=p.read_text()
a='''                if(U32(window)==0){
                    start=p+1;stop=p+5;distance=r0;'''
b='''                if((U32(window)&0xffffff)==0){
                    start=p+1;stop=p+4+(BYTE(window>>24)==0);distance=r0;'''
assert s.count(a)==1
s=s.replace(a,b)
a='''        if(end-stop<8)break;
        if constexpr(experiment==420)'''
b='''        if(end-stop<8)break;
        if constexpr(experiment!=420){
            if(stop==cursor+4){
                cursor=stop;
                continue;
            }
        }
        if constexpr(experiment==420)'''
assert s.count(a)==1
p.write_bytes(s.replace(a,b).encode())
