#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
static double us(Clock::duration x){return std::chrono::duration<double,std::micro>(x).count();}
int wmain(int argc,wchar_t** argv)try{
    check((argc==5 || argc==6) && SetProcessAffinityMask(GetCurrentProcess(),1));
    unsigned first=argc==6?unsigned(std::stoul(argv[5])):694;
    Adapter a(argv[2]),b(argv[3]);
    Context base(a),study(b);
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setWalk"));
    check(set!=nullptr);
    std::ifstream manifest(argv[4]);
    std::string group;unsigned frame=0;
    check(bool(manifest>>group>>frame));
    Bytes gold(capacity),packed(capacity),out(block);
    puts("set,frame,raw,tag,packed,trial,mode,enc,dec");
    visitFrames(argv[1],[&](const char* name,unsigned i,char* src,size_t n){
        if(!manifest || group!=name || frame!=i)return;
        auto len=base.pack(src,n,gold.data());
        check(Byte(gold[0])==151);
        for(int t=-1;t<3;++t)for(unsigned j=0;j<14;++j){
            unsigned m=(j+i+3*(t+1))%14;
            unsigned id=m<2?654:first+m-2;
            set(id);
            auto start=Clock::now();
            auto bytes=(m?study:base).pack(src,n,packed.data());
            auto stop=Clock::now();
            if(m<=1)check(bytes==len && !std::memcmp(packed.data(),gold.data(),len));
            check(Byte(packed[0])==151);
            std::fill_n(out.data(),n,char(0xcd));
            auto d0=Clock::now();
            auto decoded=a.decode(packed.data(),bytes,out.data(),n,&base.opt);
            auto d1=Clock::now();
            check(decoded==n && !std::memcmp(out.data(),src,n));
            printf("%s,%u,%zu,151,%zu,%d,%u,%.3f,%.3f\n",name,i,n,bytes,t,m?id:659,us(stop-start),us(d1-d0));
        }
        std::fflush(stdout);
        manifest>>group>>frame;
    });
    check(manifest.eof());
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
