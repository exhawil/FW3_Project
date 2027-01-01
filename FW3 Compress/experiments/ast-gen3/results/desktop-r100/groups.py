from pathlib import Path
import sys
d=Path(sys.argv[1])
def edit(name,changes):
    f=d/name
    s=f.read_text()
    for a,b in changes:
        assert s.count(a)==1,a
        s=s.replace(a,b)
    f.write_bytes(s.encode())
head=r'''
#include <chrono>
namespace lit100 {
using W=unsigned long long;
static thread_local W row[24][8];
static W now(){return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();}
extern "C" __declspec(dllexport) void getAttempts(W* dst){
    std::memcpy(dst,row,sizeof row);
    std::memset(row,0,sizeof row);
}
}
'''
edit("duo-wide.hpp",[("#pragma once","#pragma once\n"+head)])
edit("yield-compact.hpp",[("return fast.scanWords(args...);","return fast.verify(args...);")])
p=d/"phrase-scan.hpp"
s=p.read_text()
a=s.index("    template<U variant=0>")
b=s.index("        for(i+=shift/10",a)
body=s[a:b].replace("    template<U variant=0>", "    template<U trial>\n    __declspec(noinline)").replace("U scanWords(","U mix(")
body=body.replace("        U t=0,i=0,shift=0;", """        constexpr U variant=0;
        U t=0,i=0,shift=0,j=0;
        constexpr U factor=trial<4?1:trial<10?2:4;
        constexpr U step=trial==0?0:trial<4?trial+3:trial<10?trial+5:trial+12;
#pragma clang loop unroll_count(factor)
""")
body=body.replace("            auto p=v+i;","""            if constexpr(step){
                if((i&(8*factor-1))==0 && j+step<=t){
#pragma clang loop unroll(full)
                    for(U h=0;h<step;++h)++hist[dst[j+h]];
                    j+=step;
                }
            }
            auto p=v+i;""")
body+=s[s.index("        for(i+=shift/10"):s.index("        if constexpr(variant&4)")]+"""
        for(;j<t;++j)++hist[dst[j]];
        return t;
    }
"""
n=17
body+="""
    U verify(const B* v,U n,uint16_t* dst,U* hist)const{
        using namespace lit100;
        static thread_local uint16_t reference[131080];
        static thread_local U serial=0;
        U f[alpha+1]{};
        if(n>131072)std::abort();
        U t=scanWords(v,n,reference,f);
        U start=(serial++*7)%COUNT;
        for(U k=0;k<COUNT;++k){
            U id=(start+k)%COUNT;
            std::memset(hist,0,sizeof(U)*alpha);
            U out=0;
            auto before=now();
            switch(id){
CASES
            }
            auto elapsed=now()-before;
            if(out!=t || std::memcmp(reference,dst,2*t) || std::memcmp(hist,f,sizeof(U)*alpha))std::abort();
            auto r=row[id];
            ++r[0];r[1]+=n;r[2]+=elapsed;r[3]+=t;
            if(n>=8192){++r[4];r[5]+=n;r[6]+=elapsed;r[7]+=t;}
        }
        return t;
    }
""".replace("COUNT",str(n)).replace("CASES","\n".join("            case %d: out=mix<%d>(v,n,dst,hist);break;"%(i,i) for i in range(n)))
p.write_bytes((s[:s.rindex("};")]+body+"};\n}\n").encode())
