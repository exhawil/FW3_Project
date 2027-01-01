from pathlib import Path
import sys
p=Path(sys.argv[1])
f=p/'scout.inc'
s=f.read_text()
a="""            start=q;
#ifdef MISS_AUDIT"""
b="""            if constexpr(initial){
                if(stop-p<=9 && end-stop>=4){
                    auto challenge=[&](U32 old,U32 now,const BYTE* here){
                        if(!hit(old,now,here))return false;
                        U32 d=U32(here-frame)+1-position(old);
                        if(MEM_read32(stop)!=MEM_read32(stop-d))return false;
                        auto tail=extend(here+prefix,d);
                        if(tail<stop+4)return false;
                        if(here!=p && here-d>first && here[-1]==(here-d)[-1])--here;
                        start=here;stop=tail;distance=d;
                        r2=r1;r1=r0;r0=distance;
                        return true;
                    };
                    if(challenge(left,l,p) || challenge(right,r,p+1))return true;
                }
            }
            start=q;
#ifdef MISS_AUDIT"""
assert s.count(a)==1
f.write_bytes(s.replace(a,b).encode())
