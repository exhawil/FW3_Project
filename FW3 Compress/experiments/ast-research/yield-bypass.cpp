// Cross the two adapters with their own policy enabled / disabled.
// Pair by frame, rotate each to every position twice on CPU 0.
#include "sequence-driver.hpp"
#include "wide-policy.hpp"
#include <chrono>
using Fn=void(*)(unsigned);
using Clock=std::chrono::steady_clock;
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);
    Context old(a),next(b);
    Fn set[]={Fn(GetProcAddress(a.lib,"setDuo")),Fn(GetProcAddress(b.lib,"setDuo"))};
    check(set[0] && set[1]);
    Bytes gold(capacity),packet(capacity),out(block);
    puts("set,frame,raw,packed,method,votes,trial,mode,us,cycles");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        if(name[1]<'3')return;
        set[0](0);
        size_t expected=old.pack(p,n,gold.data());
        auto votes=wide::votes((const Byte*)p,n);
        auto at=9+(Byte(gold[0])==243?(n+131071)/131072:0);
        auto method=Byte(gold[at]);
        check(method==139 || method==175);
        for(int t=-1;t<8;++t)for(unsigned j=0;j<4;++j){
            unsigned mode=(i+unsigned(t+1)+(t>=4?3-j:j))%4;
            set[mode>>1]((mode&1)?4:0);
            auto& ctx=mode<2?old:next;
            ULONG64 c0,c1;
            check(GetCurrentProcessorNumber()==0 && QueryThreadCycleTime(GetCurrentThread(),&c0));
            auto start=Clock::now();
            auto size=ctx.pack(p,n,packet.data());
            auto stop=Clock::now();
            check(QueryThreadCycleTime(GetCurrentThread(),&c1) && GetCurrentProcessorNumber()==0);
            check(size==expected && !memcmp(packet.data(),gold.data(),size));
            ctx.restore(packet.data(),size,p,out.data(),n);
            printf("%c,%u,%zu,%zu,%u,%u,%d,%u,%.3f,%llu\n",name[1],i,n,size,method,votes,t,mode,
                    std::chrono::duration<double,std::micro>(stop-start).count(),c1-c0);
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
