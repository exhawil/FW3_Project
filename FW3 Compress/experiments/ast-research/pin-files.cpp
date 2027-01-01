#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
using Fn=void(*)(unsigned);

int wmain(int argc,wchar_t** argv)try{
    check(argc>4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter base(argv[1]),fixed(argv[2]),screen(argv[3]);
    for(auto lib:{base.lib,fixed.lib,screen.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(lib,name));check(f);f(4);
    }
#ifndef JOINT_FILES
    auto set=Fn(GetProcAddress(screen.lib,"setRoute"));check(set);set(5);
#endif
    Context x(base),y(fixed),oracle(screen);
    Bytes raw(block),gold(capacity),expected(capacity),packet(capacity+4096),out(block+4096);
    puts("file,frame,raw,pass,mode,packed,changed,enc,dec,ec,dc");
    for(int i=4;i<argc;++i){
        std::ifstream file(argv[i],std::ios::binary);check(bool(file));
        for(int j=0;;++j){
            file.read(raw.data(),block);
            size_t n=file.gcount();
            if(!n){check(file.eof());break;}
            auto z=x.pack(raw.data(),n,gold.data());
            auto r=oracle.pack(raw.data(),n,expected.data());
#ifdef JOINT_FILES
            oracle.restore(expected.data(),r,raw.data(),out.data(),n);
            y.restore(expected.data(),r,raw.data(),out.data(),n);
            x.restore(gold.data(),z,raw.data(),out.data(),n);
#else
            x.restore(expected.data(),r,raw.data(),out.data(),n);
            y.restore(gold.data(),z,raw.data(),out.data(),n);
#endif
            bool change=z!=r || std::memcmp(gold.data(),expected.data(),r);
            for(int t=-1;t<6;++t)for(int k=0;k<2;++k){
                auto m=(i+j+t+1+k)&1;
                auto& ctx=m?y:x;
                size_t off=64*((i+j+t+1)%64);
                auto p=packet.data()+off,dst=out.data()+off;
                std::memset(p,0x45,capacity);std::memset(dst,0xcd,n);
                ULONG64 a,b,c,d;
                check(QueryThreadCycleTime(GetCurrentThread(),&a));
                auto start=Clock::now();
                auto bytes=ctx.pack(raw.data(),n,p);
                auto packed=Clock::now();
                check(QueryThreadCycleTime(GetCurrentThread(),&b));
                check(bytes==(m?r:z) && !memcmp(p,m?expected.data():gold.data(),bytes));
                check(QueryThreadCycleTime(GetCurrentThread(),&c));
                auto decode=Clock::now();
                auto restored=ctx.a.decode(p,bytes,dst,n,&ctx.opt);
                auto done=Clock::now();
                check(QueryThreadCycleTime(GetCurrentThread(),&d));
                check(restored==n && !memcmp(dst,raw.data(),n));
                auto ns=[](auto x){return std::chrono::duration_cast<std::chrono::nanoseconds>(x).count();};
                printf("%d,%d,%zu,%d,%d,%zu,%d,%lld,%lld,%llu,%llu\n",i-4,j,n,t,m,bytes,
                       int(m&&change),ns(packed-start),ns(done-decode),b-a,d-c);
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
