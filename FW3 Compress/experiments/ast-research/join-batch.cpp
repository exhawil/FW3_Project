#define CMD_ALL_ACTIVE
#define JOIN_COMPARE
#include "core-queue.hpp"
using Fn=void(*)(unsigned);
struct Selector{Fn enable,kernel,select;};
static Selector set[2];
static void switchMode(unsigned code){
    auto s=set[code&1];
    s.enable(4);s.kernel(4);s.select(code>=16002?7:0);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter a(argv[2]),b(argv[3]);
    unsigned j=0;
    for(auto ptr:{&a,&b}){
        auto& s=set[j++];
        s.enable=Fn(GetProcAddress(ptr->lib,"setDuo"));
        s.kernel=Fn(GetProcAddress(ptr->lib,"setDuoKernel"));
        s.select=Fn(GetProcAddress(ptr->lib,"setJoin"));
        check(s.enable && s.kernel && s.select);
    }
    Cores cpu;check(cpu.all.size()==20);
    for(auto group:{"01-easy","02-medium"}){
        printf("group,%s\n",group);Queue::header();
        Batch data(610000000);
        size_t pos=0;
        for(unsigned i=0;i<1000;++i){
            char name[32];std::snprintf(name,sizeof name,"%04u.bin",i);
            std::ifstream f(fs::path(argv[1])/group/name,std::ios::binary|std::ios::ate);
            check(bool(f));size_t n=size_t(f.tellg());f.seekg(0);
            check(n<=data.input.size()-pos && f.read(data.input.data()+pos,n));pos+=n;
        }
        check(pos==data.input.size());
        std::vector<Bytes> refs[4];for(auto& v:refs)v.resize(data.count);
        for(unsigned width:{1,20}){
            Queue q(cpu,a,b,data,width);
            q.selectCodec=switchMode;
            std::vector<unsigned> place(width,width==1?cpu.p.front():64);
            constexpr unsigned order[]={0,1,3,2};
            for(int t=-1;t<4;++t)for(auto m:order){
                unsigned k=(m+std::max(0,t))%4;
                refs[k].swap(data.reference);
                q.run(width==1?"single":"parallel",t,k,16000+k,false,place,fifo);
                refs[k].swap(data.reference);
            }
#ifdef JOIN_SAME
            check(refs[0]==refs[1] && refs[2]==refs[3]);
#endif
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
