#include "sequence-driver.hpp"
#include <chrono>
using Counter=unsigned long long;
static auto now(){return std::chrono::steady_clock::now();}
static auto ns(auto d){return std::chrono::duration_cast<std::chrono::nanoseconds>(d).count();}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);
    for(auto h:{a.lib,b.lib})for(auto name:{"setDuo","setDuoKernel"}){
        auto f=(void(*)(unsigned))GetProcAddress(h,name);check(f);f(4);
    }
    auto meter=(void(*)(Counter*))GetProcAddress(b.lib,"commandMeter");check(meter);
    auto literal=(void(*)(Counter*))GetProcAddress(b.lib,"takeDuo");check(literal);
    Context ref(a),trial(b);Bytes old(capacity),buf(capacity),out(block);
    puts("set,frame,pass,packed,enc,dec,rank,model,emit,finish,read,resolve,copy,load,pop,writes,commands,fallback,reads,restored,plainHash,mapHash,inverse,scan,tree,bits,table,symbols,literal,sections,reserved,items,tokens,expanded,wire,raw");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* p,size_t n){
        if(name[1]>'2')return;
        auto len=ref.pack(p,n,old.data());
        ref.restore(old.data(),len,p,out.data(),n);
        Counter t[16],x[16];meter(t);literal(x);
        for(int pass=-1;pass<3;++pass){
            std::fill_n(out.data(),n,char(0xcd));
            auto start=now();
            auto size=trial.pack(p,n,buf.data());
            auto packedAt=now();
            // Shared timing slots are also used by the encoder.
            literal(x);meter(t);
            auto mid=now();
            auto got=b.decode(buf.data(),size,out.data(),n,&trial.opt);
            auto end=now();meter(t);literal(x);
            check(got==int64_t(n) && !memcmp(p,out.data(),n));
            check(size==len && !memcmp(buf.data(),old.data(),len));
            printf("%c,%u,%d,%zu,%lld,%lld",name[1],i,pass,size,ns(packedAt-start),ns(end-mid));
            for(int j=0;j<14;++j)printf(",%llu",t[j]);
            for(auto value:x)printf(",%llu",value);
            puts("");
        }
    });
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
