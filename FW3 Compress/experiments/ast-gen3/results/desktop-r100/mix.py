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
        constexpr U lanes=trial==1?8:trial==2?4:trial==3?1:0;
        constexpr U step=trial==4?2:trial==5?4:trial==6?6:trial==7?7:0;
        constexpr U stripe=trial==8?256:trial==9?1024:trial==10?4096:0;
        alignas(64) U banks[lanes?lanes:1][alpha]{};
        if constexpr(!lanes)(void)banks;
        """)
body=body.replace("            auto p=v+i;","""            if constexpr(step){
                if(j+step<=t){
#pragma clang loop unroll(full)
                    for(U h=0;h<step;++h)++hist[dst[j+h]];
                    j+=step;
                }
            }
            if constexpr(stripe){
                if(i && !(i&(stripe-1))){
                    for(;j<t;++j)++hist[dst[j]];
                }
            }
            auto p=v+i;""")
body=body.replace("            t+=std::popcount(rule&255);","""            t+=std::popcount(rule&255);
            if constexpr(lanes){
                alignas(16) uint16_t counted[8];
                _mm_store_si128((__m128i*)counted,result);
#pragma clang loop unroll(full)
                for(U h=0;h<8;++h)++banks[h%lanes][counted[h]];
            }""")
body=body.replace("perm[rule&255]", "((lanes?pad:perm)[rule&255])")
s=s.replace("struct Fast {","""inline constexpr auto pad=[](){
    auto out=perm;
    for(U m=0;m<256;++m)for(U at=2*std::popcount(m);at<16;++at)out[m].indices[at]=128;
    return out;
}();
struct Fast {""")
body+="""
        if constexpr(lanes){
            for(U h=0;h<lanes;++h)for(U k=0;k<alpha;++k)hist[k]+=banks[h][k];
            hist[0]-=i-t;j=t;
        }
"""+s[s.index("        for(i+=shift/10"):s.index("        if constexpr(variant&4)")]+"""
        for(;j<t;++j)++hist[dst[j]];
        return t;
    }
"""
n=11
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
