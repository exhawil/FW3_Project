#include "core-queue.hpp"
using Select=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check((argc==5 || argc==6) && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter old(argv[2]),lab(argv[3]);
    Context frozen(old),test(lab);
    std::unique_ptr<Adapter> third;
    std::unique_ptr<Context> fixed;
    if(argc==6){
        third=std::make_unique<Adapter>(argv[5]);
        fixed=std::make_unique<Context>(*third);
    }
    auto set=Select(GetProcAddress(lab.lib,"setStream"));
    if(!set)set=Select(GetProcAddress(lab.lib,"setCodes"));
    bool store=!set;
    if(store)set=Select(GetProcAddress(lab.lib,"setWalk"));
    check(set!=nullptr || fixed);
    unsigned count=unsigned(std::stoul(argv[4]))+2;
    if(fixed)check(count==3 && !set);
    Bytes src(610000000),gold(capacity),packed(capacity),out(block);
    load(src,argv[1],false);
    puts("frame,raw,tag,packed,trial,mode,wall");
    for(size_t i=0;i*block<src.size();i+=5){
        char* p=src.data()+i*block;
        auto n=std::min(block,src.size()-i*block);
        size_t bytes=frozen.pack(p,n,gold.data());
        for(int t=-1;t<6;++t)for(unsigned j=0;j<count;++j){
            constexpr unsigned cycle[6][3]={{0,1,2},{1,2,0},{2,0,1},{0,2,1},{2,1,0},{1,0,2}};
            unsigned m=fixed?cycle[(i/5+t+1)%6][j]:unsigned((j+i/5+3*(t+1))%count);
            if(set)set(store?(m<2?654:m+659):(m?m-1:0));
            auto& ctx=m==2 && fixed?*fixed:m?test:frozen;
            auto start=Clock::now();
            auto size=ctx.pack(p,n,packed.data());
            double us=1000*ms(Clock::now()-start);
            check(bytes==size && !std::memcmp(gold.data(),packed.data(),bytes));
            frozen.restore(packed.data(),bytes,p,out.data(),n);
            printf("%zu,%zu,%u,%zu,%d,%u,%.3f\n",i,n,unsigned(Byte(gold[0])),bytes,t,m,us);
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
