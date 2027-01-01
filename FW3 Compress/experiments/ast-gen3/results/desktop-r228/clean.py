from pathlib import Path
import sys
p=Path(sys.argv[1])/'scout.inc'
s=p.read_text()
a='            while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;'
b='''            if constexpr(experiment==650 || experiment==573){
                // Both ranges end immediately before a verified table match.
                // Clamp the extension to the current literal run.
                if(q-distance-first>=8){
                    U64 v=MEM_readLE64(q-8)^MEM_readLE64(q-distance-8);
                    auto k=std::min<size_t>(size_t(q-anchor),std::countl_zero(v)/8);
                    q-=k;
                    if(k==8)while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
                }else while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
            }else while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;'''
assert s.count(a)==1
p.write_text(s.replace(a,b))
