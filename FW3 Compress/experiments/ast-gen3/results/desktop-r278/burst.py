from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
s=(lab/'micro.py').read_text()
exec(s[:s.index('p.write_text(s)')])
change('if(first3 | ((opt!=1 && opt!=4) && second3)){','if(first3 | second3){')
change('''                    if constexpr(opt>=4){
                        if(extra){start=cursor+1;stop=cursor+5;distance=r0;goto found;}
                    }''','')
change('''                        if constexpr(opt==3 || opt==5){
                            if(end-next>=8){put(cursor+2);put(next-2);}
                        }
                        cursor=next;anchor=cursor;''','''                        if constexpr(opt==1 || opt==4){
                            if(end-next>=8)put(next-2);
                        }else if constexpr(opt==2){
                            if(end-next>=8)put(cursor+2);
                        }else if constexpr(opt==5){
                            if(end-next>=8){put(cursor+2);put(next-2);}
                        }
                        if constexpr(opt>=3){
                            // Fuse runs of changed low bytes followed by equal high
                            // bytes. Require both ends to differ. No new distance.
                            U32 run=0;
                            auto out=st.tokens+st.size;
                            while(end-next>=12){
                                auto delta=MEM_readLE64(next)^MEM_readLE64(next-r0);
                                if(U32(delta)>255 || !BYTE(delta) || !BYTE(delta>>32))break;
                                localRoute.lit[run]=next[0];
                                out[run++]={0,1,0,0,0};
                                if constexpr(opt==5)put(next+2);
                                next+=4;
                            }
                            st.size+=run;localRoute.lit+=run;
                            st.freq[1]+=run;st.freq[128]+=run;st.freq[224]+=run;
                        }
                        cursor=next;anchor=cursor;''')
p.write_text(s)
