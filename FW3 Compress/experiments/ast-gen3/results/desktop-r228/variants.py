from pathlib import Path
import sys
root=Path(sys.argv[1])
p=root/'slot.hpp'
s=p.read_text()
def change(a,b):
    global s
    assert s.count(a)==1,a
    s=s.replace(a,b)
change('template<unsigned mode,bool tracing=false,unsigned experiment=0,unsigned store=0,unsigned strideTest=0,bool directTape=false,unsigned route=0>', '''static thread_local unsigned trialArm;
extern "C" __declspec(dllexport) void setTrial(unsigned v){trialArm=v;}
template<unsigned mode,bool tracing=false,unsigned experiment=0,unsigned store=0,unsigned strideTest=0,bool directTape=false,unsigned route=0,unsigned opt=0>''')
dispatch='return parse<mode,false,experiment,0,0,true,ROUTE_SLOT>(ms,seq,rep,src,len);'
change(dispatch,'''if constexpr(experiment==650 || experiment==573){
                switch(trialArm){
'''+'\n'.join(f'                case {i}:return parse<mode,false,experiment,0,0,true,ROUTE_SLOT,{i}>(ms,seq,rep,src,len);' for i in range(1,6))+'''
                }
            }
            '''+dispatch)
p.write_text(s)
p=root/'scout.inc'
s=p.read_text()
change('        if constexpr((variant==3', '''        if constexpr(opt==1){
            if constexpr(initial){
                if(neither & !recent & (U32(window)!=0))return false;
            }else if(neither & !recent)return false;
        }
        if constexpr((variant==3''')
change('            while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;', '''            if constexpr(opt==2){
                // Both loads end immediately before a verified table match.
                // Never consume a byte before the literal run or its prefix.
                if(q-distance-first>=8){
                    U64 v=MEM_readLE64(q-8)^MEM_readLE64(q-distance-8);
                    auto k=std::min<size_t>(size_t(q-anchor),std::countl_zero(v)/8);
                    q-=k;
                    if(k==8)while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
                }else while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;
            }else while(q>anchor && q-distance>first && q[-1]==(q-distance)[-1])--q;''')
change('        U64 x=MEM_readLE64(p),y=x>>8;', '''        if constexpr(opt==3 && initial){
            if(size_t(p+1-first)>=r0 && MEM_readLE64(p+2)==MEM_readLE64(p+2-r0)){
                start=p+2-(p[1]==(p+1-r0)[0]);distance=r0;
                stop=extend(p+10,r0);
                return true;
            }
        }
        U64 x=MEM_readLE64(p),y=x>>8;''')
change('            trace.fail();previousPlain=trace.clear;\n#endif\n            return false;', '''            trace.fail();previousPlain=trace.clear;
#endif
            if constexpr(initial && (opt==4 || opt==5)){
                // A chain can terminate at the first unequal byte while
                // the rest of the field continues on the previous stride.
                if(r1<=pos+1-lower && MEM_read32(p+1)==MEM_read32(p+1-r1)){
                    distance=r1;
                    start=p+1;stop=extend(p+5,r1);
                    std::swap(r0,r1);
                    return true;
                }
            }
            return false;''')
change('        if(recent){','''        if constexpr(opt==5){
            if constexpr(initial){
                if(neither & !recent & (U32(window)!=0) && !(r1<=pos+1-lower && MEM_read32(p+1)==MEM_read32(p+1-r1)))return false;
            }else if(neither & !recent)return false;
        }
        if(recent){''')
p.write_text(s)
