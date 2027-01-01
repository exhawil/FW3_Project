#define ROUTE_DIAG
#define CMD_ALL_ACTIVE
#include "core-queue.hpp"
using Fn=void(*)(unsigned);
static Fn enable,kernel;
static void setup(unsigned){enable(4);kernel(4);}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);Adapter a(argv[2]),b(argv[3]);Cores cpu;check(cpu.all.size()==20);
    enable=Fn(GetProcAddress(b.lib,"setDuo"));kernel=Fn(GetProcAddress(b.lib,"setDuoKernel"));
    auto take=(void(*)(uint64_t*))GetProcAddress(b.lib,"takeRoute");
    check(enable && kernel && take);
    Context ref(a);
    for(auto name:{"setDuo","setDuoKernel"}){
        auto f=Fn(GetProcAddress(a.lib,name));check(f);f(4);
    }
    for(auto group:{"01-easy","02-medium"}){
        printf("group,%s\n",group);Queue::header();
        Batch data(610000000);
        size_t pos=0;
        for(unsigned j=0;j<1000;++j){
            char name[32];std::snprintf(name,sizeof name,"%04u.bin",j);
            std::ifstream f(fs::path(argv[1])/group/name,std::ios::binary|std::ios::ate);
            check(bool(f));size_t n=size_t(f.tellg());f.seekg(0);
            check(n<=data.input.size()-pos && f.read(data.input.data()+pos,n));pos+=n;
        }
        check(pos==data.input.size());
        for(size_t j=0;j<data.count;++j){
            auto p=data.packed.data()+j*capacity;
            auto n=data.len(j);
            auto z=ref.pack(data.input.data()+j*block,n,p);
            ref.restore(p,z,data.input.data()+j*block,data.decoded.data()+j*block,n);
            data.reference[j].assign(p,p+z);
        }
        for(unsigned width:{1,20}){
            Queue q(cpu,a,b,data,width);
            q.selectCodec=setup;q.readRoute=take;
            std::vector<unsigned> cpus(width,width==1?cpu.p.front():64);
            for(int t=-1;t<(width==1?3:6);++t){
                q.run(width==1?"single":"parallel",t,0,1763,false,cpus,fifo);
                for(auto& r:data.ticks){
                    printf("meter");
                    for(int k=0;k<10;++k)printf(",%llu",r.route[k]);
                    puts("");
                }
            }
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
