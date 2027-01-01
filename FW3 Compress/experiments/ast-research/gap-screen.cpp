#include "core-queue.hpp"
using Select=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check((argc==6 || argc==7) && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter old(argv[2]),lab(argv[3]);
    Context frozen(old),test(lab);
    auto set=Select(GetProcAddress(lab.lib,"setWalk"));
    check(set!=nullptr);
    unsigned first=unsigned(std::stoul(argv[4]));
    unsigned count=unsigned(std::stoul(argv[5]))+2;
    std::unique_ptr<Adapter> previous;
    std::unique_ptr<Context> shifted;
    if(argc==7){
        previous=std::make_unique<Adapter>(argv[6]);
        shifted=std::make_unique<Context>(*previous);
    }
    Bytes shiftedBytes(capacity);
    Bytes src(610000000),gold(capacity),packed(capacity),out(block);
    load(src,argv[1],false);
    puts("frame,raw,tag,packed,trial,mode,enc,dec");
    for(size_t i=0;i*block<src.size();i+=5){
        char* p=src.data()+i*block;
        auto n=std::min(block,src.size()-i*block);
        size_t bytes=frozen.pack(p,n,gold.data());
        if(Byte(gold[0])!=243)continue;
        size_t prev=shifted?shifted->pack(p,n,shiftedBytes.data()):0;
        size_t exact[4]={};
        Bytes cache(first==775?4*capacity:0);
        for(int t=-1;t<5;++t)for(unsigned j=0;j<count;++j){
            unsigned m=unsigned((j+i/5+3*(t+1))%count);
            auto id=m<2?654:first+m-2;
            set(id);
            auto start=Clock::now();
            auto size=(m?test:frozen).pack(p,n,packed.data());
            auto stop=Clock::now();
            if(m<=1)check(bytes==size && !std::memcmp(gold.data(),packed.data(),bytes));
            if(id>=775 && id<=786){
                unsigned group=(id-775)/3;
                check(cache.size()>=4*capacity);
                char* expected=cache.data()+group*capacity;
                if(!exact[group]){
                    exact[group]=size;
                    std::memcpy(expected,packed.data(),size);
                }else check(size==exact[group] && !std::memcmp(expected,packed.data(),size));
                if(!group)check(bytes==size && !std::memcmp(gold.data(),packed.data(),bytes));
            }
            if(id>=726 && id<=729)check(size==prev && !std::memcmp(shiftedBytes.data(),packed.data(),size));
            check(Byte(packed[0])==243);
            std::fill_n(out.data(),n,char(0xcd));
            auto d0=Clock::now();
            auto decoded=old.decode(packed.data(),size,out.data(),n,&frozen.opt);
            auto d1=Clock::now();
            check(decoded==n && !std::memcmp(out.data(),p,n));
            printf("%zu,%zu,243,%zu,%d,%u,%.3f,%.3f\n",i,n,size,t,m?id:659,1000*ms(stop-start),1000*ms(d1-d0));
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
