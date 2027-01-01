#include "adapter.hpp"
#include <chrono>
using Tick=std::chrono::steady_clock;
using Us=std::chrono::duration<double,std::micro>;
int wmain(int argc,wchar_t** argv)try{
    check(argc>4 && SetProcessAffinityMask(GetCurrentProcess(),1));
    Adapter a(argv[2]),b(argv[3]);Context base(a),lab(b);
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setMini"));check(set!=nullptr);
    Bytes gold(capacity),packed(capacity),out(block),raw(block),first(capacity);
    puts("file,frame,raw,trial,mode,packed,changed,enc,dec");
    for(int i=4;i<argc;++i){
        std::ifstream f(argv[i],std::ios::binary|std::ios::ate);
        check(bool(f) && f.tellg()>0);
        size_t left=size_t(f.tellg());f.seekg(0);
        for(unsigned frame=0;left;++frame){
            auto n=std::min(block,left);left-=n;
            auto p=raw.data();
            check(bool(f.read(p,n)));
            auto ref=base.pack(p,n,gold.data());
            bool change=(unsigned char)gold[0]==151 && (unsigned char)gold[9]==139 && (gold[10] || gold[11] || gold[12]);
            lab.restore(gold.data(),ref,p,out.data(),n);
            size_t unique=0;
            for(int t=-1;t<9;++t)for(unsigned j=0;j<3;++j){
                unsigned slot=(frame+i+j+t+1)%3;
                int m=slot==2?4:int(slot)-1;
                Context& c=m<0?base:lab;
                set(m>0?m:0);
                auto t0=Tick::now();
                auto bytes=c.pack(p,n,packed.data());
                auto t1=Tick::now();
                set(0);
                std::fill_n(out.data(),n,char(0xcd));
                auto d0=Tick::now();
                auto got=c.a.decode(packed.data(),bytes,out.data(),n,&c.opt);
                auto d1=Tick::now();
                check(got==n && !std::memcmp(p,out.data(),n));
                if(m<=0 || !change)check(bytes==ref && !std::memcmp(gold.data(),packed.data(),bytes));
                else{
                    check(bytes<=ref && (unsigned char)packed[9]==244);
                    if(!unique){unique=bytes;std::memcpy(first.data(),packed.data(),bytes);}
                    check(bytes==unique && !std::memcmp(first.data(),packed.data(),bytes));
                }
                printf("%d,%u,%zu,%d,%d,%zu,%d,%.3f,%.3f\n",i-4,frame,n,t,m,bytes,int(change),Us(t1-t0).count(),Us(d1-d0).count());
            }
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
