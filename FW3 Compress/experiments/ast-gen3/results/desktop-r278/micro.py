from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
source=(lab.parent/'desktop-r228/quartet.py').read_text()
exec(source[:source.index("change('            trace.fail();")])
change('    auto attempt=', '''    U32 micro=~U32(0);
    auto attempt=''')
change('''                if(U32(window)==0){
                    start=p+1;stop=p+5;distance=r0;
                    return true;
                }''','''                if constexpr(opt){
                    micro=U32(window);
                }else if(U32(window)==0){
                    start=p+1;stop=p+5;distance=r0;
                    return true;
                }''')
mark='if(attempt.template operator()<true,trial==5 || trial==7>(cursor))goto found;'
change(mark,mark+'''
            if constexpr(opt && experiment!=420){
                // Initial probes start at the literal anchor. After a +2 and
                // both table misses, bytes +2,+3 are shared by both triples.
                static_assert((route&7)==3 && variant==1);
                static_assert(LINK_TICKET==23 && tier::selected==10);
                static_assert(tier::Layout<10>::gap.classify(2)==2 &&
                              tier::Layout<10>::match(1,1)==1);
                const bool first3=(micro&0xffffff)==0;
                const bool second3=(micro&0xffffff00)==0;
                if(first3 | ((opt!=1 && opt!=4) && second3)){
                    const U32 gap=first3?1:2;
                    const U32 extra=micro==0;
                    if constexpr(opt>=4){
                        if(extra){start=cursor+1;stop=cursor+5;distance=r0;goto found;}
                    }
                    auto& st=localRoute.state;
                    if(r0==st.a){
                        // Direct rank zero (the most recent distance), no residual.
                        // Both symbols and the gap context are known here.
                        ++st.freq[gap];++st.freq[128+extra];++st.freq[192+32*gap];
                        st.tokens[st.size++]={0,BYTE(gap),BYTE(extra),0,0};
                        std::memcpy(localRoute.lit,cursor,2);localRoute.lit+=gap;
                        auto next=cursor+gap+3+extra;
                        if constexpr(opt==3 || opt==5){
                            if(end-next>=8){put(cursor+2);put(next-2);}
                        }
                        cursor=next;anchor=cursor;
                        continue;
                    }
                    start=cursor+gap;stop=start+3+extra;distance=r0;goto found;
                }
            }''')
p.write_text(s)
