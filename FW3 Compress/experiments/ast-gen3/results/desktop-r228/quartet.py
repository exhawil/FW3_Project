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
change('            trace.fail();previousPlain=trace.clear;\n#endif\n            return false;', '''            trace.fail();previousPlain=trace.clear;
#endif
            if constexpr(initial && opt){
                // The recent-distance XOR spans bytes +1..+8. A matched
                // quartet at +4, followed by a mismatch, cannot be
                // recovered as a +5 quartet on the next pair. +2 failed.
                if constexpr(opt==1 || opt==2 || opt==3 || opt==4){
                    if(U32(window>>24)==0 && ((opt==2 || opt==4) || (window>>56)!=0)){
                        start=p+4-(BYTE(window>>16)==0);
                        if constexpr(opt==2 || opt==4)stop=(window>>56)?p+8:extend(p+9,r0);
                        else stop=p+8;
                        distance=r0;return true;
                    }
                }
                if constexpr(opt>=3){
                    // +3 survives without +4 only when byte +7 differs.
                    if(U32(window>>16)==0 && BYTE(window>>48)){
                        start=p+3;stop=p+7;distance=r0;return true;
                    }
                }
            }
            return false;''')
p.write_text(s)
