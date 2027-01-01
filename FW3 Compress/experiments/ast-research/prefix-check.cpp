#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
using Select=void(*)(unsigned);
using Read=size_t(*)(unsigned long long*,size_t);
static double us(Clock::duration d){return std::chrono::duration<double,std::micro>(d).count();}
struct Trial{
    Adapter old,dll;
    Context base,lab;
    Select choose;
    Read get;
    Bytes gold=Bytes(capacity),packed=Bytes(capacity),out=Bytes(block);
    Trial(wchar_t** argv):old(argv[2]),dll(argv[3]),base(old),lab(dll),
        choose(Select(GetProcAddress(dll.lib,"setWalk"))),get(Read(GetProcAddress(dll.lib,"getPrefix"))){
        check(choose && get);
    }
    void one(const char* name,unsigned i,char* src,size_t n,unsigned start){
        size_t size=base.pack(src,n,gold.data());
        auto route=Byte(gold[0])==243?243:selectProfile({(Byte*)src,n});
        for(int t=-1;t<5;++t)for(unsigned j=0;j<14;++j){
            auto k=(i+j+3*(t+1))%14;
            auto m=k==0?0u:k==1?573u:start+k-2;
            choose(m?m:573u);
            auto& ctx=m?lab:base;
            auto t0=Clock::now();
            auto bytes=ctx.pack(src,n,packed.data());
            auto t1=Clock::now();
            if(m<=573)check(size==bytes && !std::memcmp(packed.data(),gold.data(),size));
            std::fill_n(out.data(),n,char(0xcd));
            auto t2=Clock::now();
            auto got=old.decode(packed.data(),bytes,out.data(),n,&base.opt);
            auto t3=Clock::now();
            check(got==n && !std::memcmp(out.data(),src,n));
            printf("%s,%u,%zu,%u,%zu,%d,%u,%.3f,%.3f\n",name,i,n,route,bytes,t,m,us(t1-t0),us(t3-t2));
        }
        std::fflush(stdout);
    }
    void audit(const char* name,unsigned i,char* src,size_t n){
        size_t size=base.pack(src,n,gold.data());
        choose(629);
        auto bytes=lab.pack(src,n,packed.data());
        check(bytes==size && !std::memcmp(packed.data(),gold.data(),size));
        base.restore(packed.data(),bytes,src,out.data(),n);
        unsigned long long stats[24]{};
        check(get(stats,sizeof(stats))==sizeof(stats));
        auto route=Byte(gold[0])==243?243:selectProfile({(Byte*)src,n});
        printf("%s,%u,%zu,%u,%zu",name,i,n,route,size);
        for(auto x:stats)printf(",%llu",x);
        puts("");
    }
};
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Trial lab(argv);
    std::wstring_view op=argv[4];
    if(op==L"--audit"){
        puts("set,frame,raw,route,packed,probes,rep,direct,miss,retained,lost,newShort,newBack,newFull,newNear,addedBytes,lostBytes,w0,w1,w2,w3,u0,u1,u2,u3,b0,b1,b2,b3");
        visitFrames(argv[1],[&](const char* name,unsigned i,char* src,size_t n){lab.audit(name,i,src,n);});
    }else if(op==L"--screen" || op==L"--second"){
        puts("set,frame,raw,route,packed,trial,mode,enc,dec");
        Bytes data(block);
        for(auto name:{"01-easy","02-medium","03-hard"})for(unsigned i=0;i<16;++i){
            char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i%4);
            std::ifstream f(fs::path(argv[1])/name/part,std::ios::binary|std::ios::ate);
            check(bool(f) && size_t(f.tellg())>=block);
            f.seekg((size_t(f.tellg())-block)*(i/4)/3);
            check(bool(f.read(data.data(),block)));
            if(selectProfile({(Byte*)data.data(),block})!=74)continue;
            lab.one(name,i,data.data(),block,op==L"--screen"?630:642);
        }
    }else check(false);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
