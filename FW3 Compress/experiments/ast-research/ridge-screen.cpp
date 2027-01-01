#include "adapter.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
static double us(Clock::duration x){return std::chrono::duration<double,std::micro>(x).count();}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=7 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter base(argv[2]),old(argv[3]),lab(argv[4]);
    Context control(base),prior(old),study(lab);
    auto choose=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(lab.lib,"ridgeSet"));
    check(choose!=nullptr);
    int rounds=std::stoi(argv[5]);check(rounds>=0);
    std::vector<unsigned> modes={659,1414};
    for(int i=6;i<argc;++i){unsigned m=std::stoul(argv[i]);check(m>0 && m<=193);modes.push_back(m);}
    Bytes raw(610000000),ref(capacity),gold(capacity),packed(capacity),out(block);
    size_t used=0;
    for(unsigned file=0;file<1000;++file){
        char part[32];std::snprintf(part,sizeof(part),"%04u.bin",file);
        std::ifstream f(fs::path(argv[1])/part,std::ios::binary|std::ios::ate);
        check(bool(f));size_t left=size_t(f.tellg());f.seekg(0);
        check(left<=raw.size()-used && bool(f.read(raw.data()+used,left)));used+=left;
    }
    check(used==raw.size());
    puts("frame,raw,tag,trial,mode,packed,enc,dec,cycles");
    for(unsigned i=0;i*block<used;++i){
        auto src=raw.data()+i*block;size_t n=std::min(block,used-i*block);
        auto len=control.pack(src,n,ref.data());
        control.restore(ref.data(),len,src,out.data(),n);
        auto before=prior.pack(src,n,gold.data());
        control.restore(gold.data(),before,src,out.data(),n);
        check(ref[0]==gold[0]);
        if(static_cast<unsigned char>(ref[0])!=151){
            check(len==before && !std::memcmp(ref.data(),gold.data(),len));continue;
        }
        for(int t=rounds?-1:0;t<std::max(1,rounds);++t)for(size_t j=0;j<modes.size();++j){
            auto m=modes[(j+i+std::max(0,t))%modes.size()];
            if(m<=193)choose(m);
            auto& ctx=m==659?control:m==1414?prior:study;
            ULONG64 c0,c1;check(QueryThreadCycleTime(GetCurrentThread(),&c0));
            auto start=Clock::now();
            auto size=ctx.pack(src,n,packed.data());
            auto stop=Clock::now();
            check(QueryThreadCycleTime(GetCurrentThread(),&c1));
            check(packed[0]==ref[0]);
            if(m==659)check(size==len && !std::memcmp(ref.data(),packed.data(),size));
            if(m==1414 || m<=3 || (m>=25 && m<=28) || m==45 || m==73)check(size==before && !std::memcmp(gold.data(),packed.data(),size));
            std::fill_n(out.data(),n,char(0xcd));
            auto d0=Clock::now();
            auto decoded=base.decode(packed.data(),size,out.data(),n,&control.opt);
            auto d1=Clock::now();
            check(decoded==n && !std::memcmp(out.data(),src,n));
            printf("%u,%zu,151,%d,%u,%zu,%.4f,%.4f,%llu\n",i,n,t,m,size,us(stop-start),us(d1-d0),c1-c0);
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
