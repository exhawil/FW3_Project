#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
using Fn=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc>3 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter control(argv[1]),study(argv[2]);
    for(auto lib:{control.lib,study.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib,name));check(f);f(4);
    }
    auto set=Fn(GetProcAddress(study.lib,"setRoute"));check(set);
    Context x(control),y(study);
    Bytes raw(block),gold(capacity),packet(capacity+4096),out(block),saved[3];
    constexpr int order[][3]={{0,1,2},{1,2,0},{2,0,1},{2,1,0},{1,0,2},{0,2,1}};
    puts("file,frame,raw,pass,mode,packed,changed,ns,cycles");
    for(int i=3;i<argc;++i){
        std::ifstream file(argv[i],std::ios::binary);check(bool(file));
        for(int j=0;;++j){
            file.read(raw.data(),block);
            size_t n=file.gcount();
            if(!n){check(file.eof());break;}
            auto z=x.pack(raw.data(),n,gold.data());
            for(int t=-1;t<6;++t)for(auto m:order[(i+j+t+1)%6]){
#ifdef PIN_REPLAY
                constexpr unsigned chosen[]={0,PIN_REPLAY};
                static_assert(std::size(chosen)==3 && chosen[1]>0 && chosen[1]<chosen[2] && chosen[2]<8);
                unsigned mode=chosen[m];
#else
                unsigned mode=m==2?7:m;
#endif
                set(mode);
                char* dst=packet.data()+64*((i+j+t+1)%64);
                std::memset(dst,0x45,capacity);
                ULONG64 a,b;
                check(QueryThreadCycleTime(GetCurrentThread(),&a));
                auto start=Clock::now();
                auto size=y.pack(raw.data(),n,dst);
                auto end=Clock::now();
                check(QueryThreadCycleTime(GetCurrentThread(),&b));
                bool diff=z!=size || std::memcmp(dst,gold.data(),size);
                if(!m)check(!diff);
                if(t<0)saved[m].assign(dst,dst+size);
                else check(saved[m].size()==size && !std::memcmp(saved[m].data(),dst,size));
                x.restore(dst,size,raw.data(),out.data(),n);
                if(t<0)y.restore(dst,size,raw.data(),out.data(),n);
                auto ns=std::chrono::duration_cast<std::chrono::nanoseconds>(end-start).count();
                printf("%d,%d,%zu,%d,%u,%zu,%d,%lld,%llu\n",i-3,j,n,t,mode,size,int(diff),ns,b-a);
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
