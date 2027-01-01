from pathlib import Path
import sys
p=Path(sys.argv[1])/"phrase-scan.hpp"
s=p.read_text()
s=s[:s.index("    Transition(){")]+'''    Transition(){
        bits[0]=(1u<<10)|(2u<<20);
        for(U n=1;n<65536;n*=4){
            for(U j=n;j--;){
                U prev=bits[j];
                U a=prev&1023,b=(prev>>10)&1023,c=prev>>20;
                U common=(a<<11)|(b<<21)|1;
                bits[4*j+3]=common|(c<<1);
                bits[4*j+2]=bits[4*j+1]=common|(b<<1);
                bits[4*j]=common|(a<<1);
            }
        }
    }
'''+s[s.index("};\nstatic const Transition"):]
assert s.count('U t=0,i=0,shift=0;')==1
s=s.replace('U t=0,i=0,shift=0;','U t=0,i=0,shift=0,j=0;').replace('            auto p=v+i;', '''            if(j+4<=t){
                ++hist[dst[j]];++hist[dst[j+1]];
                ++hist[dst[j+2]];++hist[dst[j+3]];
                j+=4;
            }
            auto p=v+i;''')
s=s[:s.index("        if constexpr(variant&4)")]+"""        for(;j<t;++j)++hist[dst[j]];
"""+s[s.index("        return t;"):]
p.write_bytes(s.encode())
