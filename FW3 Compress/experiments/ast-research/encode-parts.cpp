#include "core-queue.hpp"
using Timer=void(*)(unsigned long long*);
using Choose=void(*)(unsigned);
int wmain(int argc,wchar_t** argv)try{
    check(argc==5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter old(argv[2]),candidate(argv[3]),lab(argv[4]);
    Context base(old),fixed(candidate),study(lab);
    auto get=Timer(GetProcAddress(lab.lib,"readPhase"));
    auto choose=Choose(GetProcAddress(lab.lib,"setWalk"));check(get && choose);
    Bytes src(610000000),packed(capacity),out(block),a(capacity),b(capacity);
    load(src,argv[1],false);
    puts("frame,raw,codec,tag,packed,trial,wall,parse,entropy,literal,stream,init,hash,unused,select,filter,codes");
    for(size_t i=0;i*block<src.size();++i){
        auto p=src.data()+i*block;
        size_t n=std::min(block,src.size()-i*block);
        size_t na=base.pack(p,n,a.data()),nb=fixed.pack(p,n,b.data());
        for(int t=-1;t<4;++t)for(int j=0;j<2;++j){
            bool use=(j+i+t+1)%2;
            choose(use?654:573);
            auto start=Clock::now();
            auto bytes=study.pack(p,n,packed.data());
            auto us=ms(Clock::now()-start)*1000;
            unsigned long long ticks[10]{};
            get(ticks);
            check(bytes==(use?nb:na) && !std::memcmp((use?b:a).data(),packed.data(),bytes));
            fixed.restore(packed.data(),bytes,p,out.data(),n);
            printf("%zu,%zu,%u,%u,%zu,%d,%.3f",i,n,use?659:573,unsigned(Byte(packed[0])),bytes,t,us);
            for(auto x:ticks)printf(",%.3f",x/1000.);
            puts("");
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
