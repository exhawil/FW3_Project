from pathlib import Path
import sys
f=Path(sys.argv[1])/'scout.inc'
s=f.read_text()
mark='        if constexpr(select){'
assert s.count(mark)==1
s=s.replace(mark,r'''        if constexpr(experiment!=420){
            auto match=[&](U32 old,U32 now,const BYTE* here){
                if((old^now)>>22)return false;
                U32 k=position(old);
                if(k<lower || k>=position(now))return false;
                const BYTE* other=frame+(k-1);
                if(end-here>=32){
                    auto u=_mm256_loadu_si256((const __m256i*)here);
                    auto v=_mm256_loadu_si256((const __m256i*)other);
                    U32 diff=~U32(_mm256_movemask_epi8(_mm256_cmpeq_epi8(u,v)));
                    unsigned same=std::countr_zero(diff);
                    if(same<prefix)return false;
                    stop=diff?here+same:extend(here+32,U32(here-other));
                }else{
                    if(!hit(old,now,here))return false;
                    stop=extend(here+prefix,U32(here-other));
                }
                q=here;
                distance=U32(here-other);
                return true;
            };
            if(!match(left,l,p) && !match(right,r,p+1))return false;
        }else if constexpr(select){''')
s=s.replace('        stop=extend(q+prefix,distance);','        if constexpr(experiment==420)stop=extend(q+prefix,distance);')
f.write_bytes(s.encode())
