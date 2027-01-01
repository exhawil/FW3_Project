#include "sequence-driver.hpp"
#include <chrono>
using Fn=void(*)(unsigned);
using Clock=std::chrono::steady_clock;
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]),c(argv[4]);
    Context ref(a),old(b),active(c);
    for(auto lib:{b.lib,c.lib}){
        auto train=Fn(GetProcAddress(lib,"setDuo"));
        auto read=Fn(GetProcAddress(lib,"setDuoKernel"));
        check(train && read);train(4);read(4);
    }
    auto take=(void(*)(uint64_t*))GetProcAddress(c.lib,"takeDuo");check(take!=nullptr);
    Bytes buf(capacity),out(block),gold(capacity);
#ifdef WIDE_DEFER
    puts("frame,raw,trial,mode,packed,enc,dec,train,compact,read,scan,tree,emit,dtable,copy,stage,lit,parts,symbols,opened,codedInput,codedWire,rawWire");
#else
    puts("frame,raw,trial,mode,packed,enc,dec,train,write,read,scan,tree,emit,dtable,copy,blocks,lit,parts,symbols,opened,codedInput,codedWire,rawWire");
#endif
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        if(name[1]!='2')return;
        size_t expected=old.pack(p,n,gold.data());
        for(int t=-1;t<3;++t)for(unsigned j=0;j<2;++j){
            unsigned m=(j+frame+t+1)%2;auto& ctx=m?active:ref;
            uint64_t stats[16];take(stats);
            auto t0=Clock::now();
            auto bytes=ctx.pack(p,n,buf.data());
            auto t1=Clock::now();
            if(m)check(expected==bytes && !memcmp(buf.data(),gold.data(),bytes));
            std::fill_n(out.data(),n,char(0xcd));
            auto t2=Clock::now();
            auto got=ctx.a.decode(buf.data(),bytes,out.data(),n,&ctx.opt);
            auto t3=Clock::now();take(stats);
            check(got==n && !memcmp(p,out.data(),n));
            auto ns=[](auto d){return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count();};
            printf("%u,%zu,%d,%u,%zu,%lld,%lld",frame,n,t,m,bytes,ns(t1-t0),ns(t3-t2));
            for(int k=0;k<16;++k)printf(",%llu",stats[k]);
            puts("");
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
