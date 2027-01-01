#include "sequence-driver.hpp"
#include <chrono>
using Clock=std::chrono::steady_clock;
int wmain(int argc,wchar_t** argv)try{
    check(argc>=4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);Context base(a),lab(b);
    auto select=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setPrice"));check(select!=nullptr);
    std::vector<unsigned> modes={0,1,2,4,7,8,16,32,64,128};
    if(argc>4){modes={0};for(int i=4;i<argc;++i)modes.push_back(std::stoul(argv[i]));}
    Bytes gold(capacity),packed(capacity),out(block);
    puts("set,frame,raw,mode,packed,identical,enc,dec");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        auto ref=base.pack(p,n,gold.data());
        bool sparse=Byte(gold[0])==151 && Byte(gold[9])==139;
        for(size_t j=0;j<modes.size();++j){
            auto mode=modes[(j+frame)%modes.size()];
            select(mode);
            auto t=Clock::now();
            auto bytes=lab.pack(p,n,packed.data());
            auto stop=Clock::now();
            std::fill_n(out.data(),n,char(0xcd));
            auto d=Clock::now();
            auto got=a.decode(packed.data(),bytes,out.data(),n,&base.opt);
            auto end=Clock::now();
            check(got==n && !std::memcmp(p,out.data(),n));
            int same=bytes==ref && !std::memcmp(gold.data(),packed.data(),ref);
            if(!mode || sparse)check(same);
            printf("%s,%u,%zu,%u,%zu,%d,%.3f,%.3f\n",name,frame,n,mode,bytes,same,
                std::chrono::duration<double,std::micro>(stop-t).count(),
                std::chrono::duration<double,std::micro>(end-d).count());
        }
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
