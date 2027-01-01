// Verify mixed 218 / stock sections, changing sizes and raw fallback.
#include "budget-parse.hpp"
#include "wide-hybrid.h"
#include <random>
using namespace wire;
using Fn=void(*)(unsigned);
static void setup(Adapter& a){
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(a.lib,name));check(f!=nullptr);f(4);
    }
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[1]),b(argv[2]);
    setup(a);setup(b);
    auto pick=Fn(GetProcAddress(a.lib,"setWideChoice"));check(pick);pick(std::stoul(argv[3]));
    Context trial(a),fixed(b);
    Bytes p(block),gold(capacity),buf(capacity),out(block);
    std::mt19937 rng(1485);
    puts("family,raw,packed,method,standard,wide,rawWide,mixed,invalid");
    for(unsigned q=0;q<=131072;++q){
        check((((q<<4)|12)&WIDE_MARK)!=WIDE_MARK);
        for(auto flag:{0u,WIDE_RAW}){
            auto word=(q<<4)|WIDE_MARK|flag;
            check((word&WIDE_MARK)==WIDE_MARK && (word&WIDE_RAW)==flag && ((word&WIDE_LEN)>>4)==q);
        }
    }
    for(unsigned family=0;family<8;++family){
        for(unsigned i=0;i<block;++i){
            auto x=rng();unsigned slice=i>>17;
            unsigned f=family<5?family:(slice+family)%5;
            p[i]=char(f==0?0:f==1?x:f==2?32+(x%48):f==3?x%7:
                     i%8192<768?x:((i%47)*3));
        }
        for(unsigned n:{4095u,4096u,4097u,8192u,16384u,32768u,65536u,131071u,131072u,131073u,262143u,262144u,262145u,524288u,1048575u,2097152u,4194303u,4194304u}){
            auto m=trial.pack(p.data(),n,gold.data());
            auto z=fixed.pack(p.data(),n,buf.data());
            check(m==z && !memcmp(buf.data(),gold.data(),z));
            fixed.restore(gold.data(),z,p.data(),out.data(),n);
            trial.restore(buf.data(),z,p.data(),out.data(),n);
            Input wire{(const Byte*)buf.data(),z};
            auto head=10+(wire[0]==243?(n+131071)/131072:0);
            auto method=wire[head-1];
            unsigned stock=0,wide=0,raw=0,mixed=0,bad=0;
            auto reject=[&](size_t len){
                check(!b.decode(buf.data(),len,out.data(),n,&fixed.opt));++bad;
            };
            buf[1]^=1;reject(z);buf[1]^=1;
            reject(z-1);
            if(method==218){
                reject(z-128);
                auto body=wire.subspan(head,z-head-128);
                size_t h=0,crc=0;
                auto dc=beginBudget(body.data(),body.size(),&h,&crc);check(dc && !crc);endBudget(dc);
                take(body,h);
                size_t corrupt=0;
                for(bool last=false;!last;){
                    auto code=peek(take(body,3),3);last=code&1;
                    auto kind=(code>>1)&3;check(kind<3);
                    auto section=take(body,kind==1?1:code>>3);
                    if(kind!=2)continue;
                    auto label=peek(section,3);
                    if((label&WIDE_MARK)==WIDE_MARK){
                        ++wide;raw+=bool(label&WIDE_RAW);
                        auto size=(label&WIDE_LEN)>>4;
                        check(size>=2048 && size<=131072);
                        corrupt=size_t(section.data()-wire.data())+2;
                    }else ++stock;
                }
                check(body.empty() && wide && corrupt);
                mixed=stock>0;
                auto saved=buf[corrupt];
                buf[corrupt]=char(Byte(saved)|0x30);reject(z);buf[corrupt]=saved;
            }else check(n<4096?method==1:method==139 || method==175);
            printf("%u,%u,%zu,%u,%u,%u,%u,%u,%u\n",family,n,z,method,stock,wide,raw,mixed,bad);
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
