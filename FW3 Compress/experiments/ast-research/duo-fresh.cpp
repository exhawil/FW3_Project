#include "adapter.hpp"
#include <chrono>
using Select=void(*)(unsigned);
using Clock=std::chrono::steady_clock;
int wmain(int argc,wchar_t** argv)try{
    check(argc>=5 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[1]),b(argv[2]),c(argv[3]);
    Context ref(a),old(b),fast(c);
    auto train=Select(GetProcAddress(b.lib,"setDuo"));
    auto read=Select(GetProcAddress(c.lib,"setDuoKernel"));
    check(train && read);train(2);read(4);
    Bytes input(block),base(capacity),packed(capacity),out(block);
    puts("file,frame,raw,baseline,packed,tag,trial,mode,us");
    for(int i=4;i<argc;++i){
        std::ifstream f(argv[i],std::ios::binary);check(bool(f));
        for(unsigned j=0;;++j){
            f.read(input.data(),block);size_t n=size_t(f.gcount());
            if(!n){check(f.eof());break;}
            auto x=ref.pack(input.data(),n,base.data());
            auto y=old.pack(input.data(),n,packed.data());
            auto tag=(unsigned char)packed[0];
            for(int t=-1;t<6;++t)for(unsigned m=0;m<3;++m){
                auto mode=(m+i+j+t+1)%3;
                Context& ctx=mode==0?ref:mode==1?old:fast;
                std::fill_n(out.data(),n,char(0xcd));
                auto start=Clock::now();
                auto got=ctx.a.decode(mode?packed.data():base.data(),mode?y:x,out.data(),n,&ctx.opt);
                auto end=Clock::now();
                check(got==n && !memcmp(input.data(),out.data(),n));
                printf("%d,%u,%zu,%zu,%zu,%u,%d,%u,%.4f\n",i-4,j,n,x,y,tag,t,mode,
                       std::chrono::duration<double,std::micro>(end-start).count());
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
