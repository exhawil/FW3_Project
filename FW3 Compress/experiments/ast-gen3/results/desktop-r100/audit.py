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
struct Meter{
    W start=now(),prev=start;
    unsigned step,layer;
    Meter(unsigned n,unsigned layer):step(layer),layer(layer){
        ++row[layer][0];row[layer][1]+=n;
    }
    void take(unsigned id){
        auto t=now();row[step][id]+=t-prev;prev=t;
    }
    ~Meter(){row[layer][2]+=now()-start;}
};
extern "C" __declspec(dllexport) void getAttempts(W* dst){
    std::memcpy(dst,row,sizeof row);
    std::memset(row,0,sizeof row);
}
}
'''
edit("duo-wide.hpp",[
    ("#pragma once","#pragma once\n"+head),
    ("        U freq[alpha+1]{},t=0;", "        lit100::Meter clocks(unsigned(n),1);\n        U freq[alpha+1]{},t=0;"),
    ("        Code code[alpha]{};","        clocks.take(3);lit100::row[2][0]+=t;\n        Code code[alpha]{};"),
    ("        U head=header;","        clocks.take(4);\n        U head=header;"),
    ("            U base=head+total/8;", "            clocks.take(5);\n            U base=head+total/8;"),
    ("                    prefix=plan.execute(dst,","                    ++lit100::row[2][1];lit100::row[2][2]+=t;\n                    prefix=plan.execute(dst,"),
    ("                    base=head+total/8;","                    clocks.take(6);lit100::row[2][3]+=prefix!=0;\n                    base=head+total/8;"),
    ("        U length[4],sum=head;", "        clocks.prev=lit100::now();++lit100::row[2][4];lit100::row[2][5]+=t;\n        U length[4],sum=head;"),
    ("        if(sum>=n+3)return raw();","        clocks.take(7);\n        if(sum>=n+3)return raw();")
])
edit("yield-compact.hpp",[
    ("    ZSTD_frameHeader f{};","    lit100::Meter clocks100(unsigned(size),0);\n    ZSTD_frameHeader f{};"),
    ("    auto& b=duo::book;", "    clocks100.take(3);\n    auto& b=duo::book;"),
    ("    train.follow.clear();", "    clocks100.take(4);\n    train.follow.clear();"),
    ("    train.follow.finish(model,b,100);", "    clocks100.take(5);\n    train.follow.finish(model,b,100);\n    clocks100.take(6);"),
    ("    at=start;auto dst=start;", "    clocks100.take(7);\n    at=start;auto dst=start;")
])
