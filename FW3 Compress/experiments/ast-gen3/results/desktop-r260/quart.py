from pathlib import Path
import sys
lab=Path(__file__).resolve().parent
source=(lab.parent/'desktop-r228/quartet.py').read_text()
exec(source[:source.index("change('            trace.fail();")])
change('        }else recent=r0<=pos+2-lower && U32(x>>16)==MEM_read32(p+2-r0);','''        }else if constexpr(opt>=3 && experiment!=420){
            if(r0<=pos+2-lower)
                window=((MEM_readLE64(p+2)^MEM_readLE64(p+2-r0))<<8)|1;
            recent=U32(window>>8)==0;
        }else recent=r0<=pos+2-lower && U32(x>>16)==MEM_read32(p+2-r0);''')
change('            trace.fail();previousPlain=trace.clear;\n#endif\n            return false;', '''            trace.fail();previousPlain=trace.clear;
#endif
            if constexpr(opt && (initial || opt>=3) && experiment!=420){
                // Both four-byte matches require equality at +4..+6.
                // Keep runs ending before +8 unless +5 would see them too.
                if((window & 0xffffff000000ull)==0){
                    const bool b3=BYTE(window>>16)==0;
                    const bool b7=BYTE(window>>48)==0;
                    const bool b8=BYTE(window>>56)==0;
                    if((b7 && !b8) || (!b7 && b3)){
                        if constexpr(!initial && opt==4){
                            if(p-anchor>32)return false;
                        }
                        if constexpr(opt==2 || opt==5){
                            // A long match at the next pair can be cheaper
                            // than spending a command on four bytes here.
                            auto at=p+step;
                            if(end-at>=12){
                                U64 v=MEM_readLE64(at);
                                for(unsigned j=0;j<2;++j){
                                    auto u=v>>(8*j);
                                    auto prev=position(table[bucket(index(u))]);
                                    if(prev>=lower && prev<pos+step+j &&
                                       !((u^MEM_readLE64(frame+(prev-1)))&0xffffffffffffull))
                                        return false;
                                }
                            }
                        }
                        start=p+4-int(b3);
                        stop=p+7+int(b7);
                        distance=r0;
                        return true;
                    }
                }
            }
            return false;''')
p.write_text(s)
