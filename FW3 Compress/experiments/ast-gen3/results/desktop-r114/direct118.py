from pathlib import Path
import sys
p=Path(sys.argv[1])/'scout.inc'
s=p.read_text()
i=s.index('            // Both table slots missed.')
j=s.index('#ifdef MISS_AUDIT',i)
s=s[:i]+'''            if constexpr(initial && experiment!=420)shortMask=U32(window);
'''+s[j:]
mark='    auto attempt='
assert s.count(mark)==1
s=s.replace(mark,'    U32 shortMask=~U32(0);\n'+mark)
mark='if(attempt.template operator()<true,trial==5 || trial==7>(cursor))goto found;'
assert s.count(mark)==1
s=s.replace(mark,mark+'''
            if constexpr(experiment!=420){
                static_assert((route&7)==3 && variant==1);
                if((shortMask&0xffffff)==0){
                    U32 len=3+(shortMask==0);
                    *localRoute.lit++=*cursor;
                    localRoute.send(tape,1,r0,len);
                    cursor+=1+len;
                    anchor=cursor;
                    continue;
                }
            }''')
p.write_bytes(s.encode())
