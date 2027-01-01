#include "core-queue.hpp"
using Meter=void(*)(unsigned long long*);
using Tune=void(*)(unsigned);
static double decode(Context& ctx,Bytes& pack,size_t bytes,char* raw,Bytes& out,size_t n){
    std::fill_n(out.data(),n,char(0xcd));
    auto start=Clock::now();
    auto got=ctx.a.decode(pack.data(),bytes,out.data(),n,&ctx.opt);
    double us=ms(Clock::now()-start)*1000;
    check(got==n && !std::memcmp(raw,out.data(),n));
    return us;
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter old(argv[2]),candidate(argv[3]),study(argv[4]);
    Context original(old),fixed(candidate),probe(study);
    Meter meter=Meter(GetProcAddress(study.lib,"takeMeter"));
    Tune tune=Tune(GetProcAddress(study.lib,"setLoop"));
    check(bool(meter)!=bool(tune));
    LARGE_INTEGER frequency;check(QueryPerformanceFrequency(&frequency));
    Bytes raw(610000000),a(capacity),b(capacity),out(block);
    load(raw,argv[1],false);
    if(meter)puts("frame,raw,codec,tag,packed,trial,wall,read,copy,blocks,seq,literal,match,empty,ll8,ml6,ml8,ml16,long32,off8,off16,far32,far512,split,other");
    else puts("frame,raw,codec,tag,packed,trial,mode,wall");
    for(size_t i=0;i*block<raw.size();++i){
        char* src=raw.data()+i*block;
        size_t n=std::min(block,raw.size()-i*block);
        auto na=original.pack(src,n,a.data()),nb=fixed.pack(src,n,b.data());
        check(a[0]==b[0]);
        if(Byte(a[0])!=243)check(na==nb && !std::memcmp(a.data(),b.data(),na));
        if(meter){
            for(int t=-1;t<4;++t)for(unsigned j=0;j<2;++j){
                bool second=(t+1+j+i)%2;
                auto& data=second?b:a;
                auto bytes=second?nb:na;
                auto wall=decode(original,data,bytes,src,out,n);
                decode(probe,data,bytes,src,out,n);
                unsigned long long z[18]{};
                meter(z);
                printf("%zu,%zu,%u,%u,%zu,%d,%.3f,%.3f,%.3f",i,n,second?654:573,unsigned(Byte(data[0])),bytes,t,wall,
                       1e6*z[0]/frequency.QuadPart,1e6*z[1]/frequency.QuadPart);
                for(unsigned k=2;k<18;++k)printf(",%llu",z[k]);
                puts("");
            }
        }else{
            if(i%5)continue;
            constexpr unsigned count=10;
            for(int t=-1;t<6;++t)for(unsigned j=0;j<count;++j){
                unsigned m=(i/5+3*(t+1)+j)%count;
                tune(m?m-1:0);
                double wall=decode(m?probe:original,b,nb,src,out,n);
                printf("%zu,%zu,654,%u,%zu,%d,%u,%.3f\n",i,n,unsigned(Byte(b[0])),nb,t,m,wall);
            }
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
