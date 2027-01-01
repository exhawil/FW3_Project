#include "sequence-driver.hpp"
#include <chrono>
using Tick=std::chrono::steady_clock;
using Us=std::chrono::duration<double,std::micro>;
int wmain(int argc,wchar_t** argv)try{
    check((argc==4 || argc==5) && SetProcessAffinityMask(GetCurrentProcess(),1));
    unsigned first=argc==5?std::stoul(argv[4]):1;
    Adapter a(argv[2]),b(argv[3]);Context base(a),lab(b);
    auto set=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(b.lib,"setMini"));check(set!=nullptr);
    Bytes gold(capacity),packed(capacity),out(block);
    puts("set,frame,raw,trial,mode,packed,enc,dec");
    visitFrames(argv[1],[&](const char* name,unsigned frame,char* p,size_t n){
        if(name[1]!='3')return;
        auto total=base.pack(p,n,gold.data());
        if(Byte(gold[0])!=151 || Byte(gold[9])!=139)return;
        check(total>=13 && (gold[10] || gold[11] || gold[12]));
        unsigned count=first==0?14:8;
        for(int t=-1;t<5;++t)for(unsigned j=0;j<count;++j){
            int m=int((frame+j+3*(t+1))%count)-1;
            if(first && m>0)m+=first-1;
            Context& c=m<0?base:lab;
            set(m>0?m:0);
            auto t0=Tick::now();
            auto bytes=c.pack(p,n,packed.data());
            auto t1=Tick::now();
            set(0);
            check(bytes<=total+3 && !std::memcmp(gold.data(),packed.data(),9));
            check(!std::memcmp(gold.data()+10,packed.data()+10,3));
            if(m>0)check(Byte(packed[9])==240+m);
            std::fill_n(out.data(),n,char(0xcd));
            auto d0=Tick::now();
            auto got=c.a.decode(packed.data(),bytes,out.data(),n,&c.opt);
            auto d1=Tick::now();
            check(got==n && !std::memcmp(p,out.data(),n));
            // A full comparison before decode warms only the control.
            if(m<=0)check(bytes==total && !std::memcmp(gold.data(),packed.data(),bytes));
            printf("%s,%u,%zu,%d,%d,%zu,%.3f,%.3f\n",name,frame,n,t,m,bytes,Us(t1-t0).count(),Us(d1-d0).count());
        }
        std::fflush(stdout);
    });
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
