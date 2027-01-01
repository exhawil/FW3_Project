#include "sequence-driver.hpp"
#include "wide-hybrid.h"
#include <chrono>
using Fn=void(*)(unsigned);
using Clock=std::chrono::steady_clock;
static Fn setup(Adapter& a){
    auto write=Fn(GetProcAddress(a.lib,"setDuo"));
    auto read=Fn(GetProcAddress(a.lib,"setDuoKernel"));
    check(write && read);write(4);read(4);
    return Fn(GetProcAddress(a.lib,"setWideChoice"));
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);
    setup(a);auto pick=setup(b);check(pick!=nullptr);
    Context old(a),next(b);
    Bytes packet(capacity),out(block);
    puts("set,frame,raw,mode,packed,method,enc,dec");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        if(name[1]>'2')return;
        size_t offset=0;
        for(unsigned j=0;j<9;++j){
            unsigned m=(j+frame)%9;
            Context& ctx=m==8?old:next;
            pick(m);
            auto start=Clock::now();
            auto bytes=ctx.pack(p,n,packet.data());
            auto stop=Clock::now();
            offset=9+(Byte(packet[0])==243?(n+131071)/131072:0);
            auto method=Byte(packet[offset]);
            check(m==8?method==217:method==175 || method==218);
            std::fill_n(out.data(),n,char(0xcd));
            auto d0=Clock::now();
            auto got=ctx.a.decode(packet.data(),bytes,out.data(),n,&ctx.opt);
            auto d1=Clock::now();
            if(got!=n || memcmp(p,out.data(),n)){
                fprintf(stderr,"restore %c %u %u method %u\n",name[1],frame,m,method);check(false);
            }
            auto us=[](auto d){return std::chrono::duration<double,std::micro>(d).count();};
            printf("%c,%u,%zu,%u,%zu,%u,%.3f,%.3f\n",name[1],frame,n,m,bytes,method,us(stop-start),us(d1-d0));
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
