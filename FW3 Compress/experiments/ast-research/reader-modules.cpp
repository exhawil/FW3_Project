// Compare four separately linked kernels on identical frame bytes.
#define READER_MODULES
#include "core-queue.hpp"
using Fn=void(*)(unsigned);
constexpr unsigned ids[]={1911,1920,1928,1929};
struct Setup{Fn enable,kernel;};
static Setup states[4];
static void choose(unsigned id){
    for(unsigned i=0;i<4;++i)if(ids[i]==id){
        states[i].enable(4);states[i].kernel(4);return;
    }
    check(false);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==7);
    Adapter control(argv[2]),b(argv[3]),c(argv[4]),d(argv[5]);
    Queue::modules[0]=&c;Queue::modules[1]=&d;
    check(std::wstring(argv[6])==L"1" || std::wstring(argv[6])==L"0");
    bool only=argv[6][0]==L'1';
    unsigned i=0;
    for(auto lib:{control.lib,b.lib,c.lib,d.lib}){
        auto& a=states[i++];
        a.enable=Fn(GetProcAddress(lib,"setDuo"));a.kernel=Fn(GetProcAddress(lib,"setDuoKernel"));
        check(a.enable && a.kernel);a.enable(4);a.kernel(4);
    }
    constexpr unsigned order[4][4]={{0,1,3,2},{1,2,0,3},{2,3,1,0},{3,0,2,1}};
    Context ref(control);
    Cores cpu;check(cpu.all.size()==20);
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
            auto& raw=data.reference[j];raw.resize(capacity);
            auto p=data.input.data()+j*block;
            auto n=data.len(j);
            raw.resize(ref.pack(p,n,raw.data()));
            ref.restore(raw.data(),raw.size(),p,data.decoded.data()+j*block,n);
            std::memcpy(data.packed.data()+j*capacity,raw.data(),raw.size());
            data.ticks[j].bytes=raw.size();
        }
        for(unsigned w:{1,20}){
            Queue q(cpu,control,b,data,w);
            q.selectCodec=choose;
            std::vector<unsigned> place(w,w==1?cpu.p.front():64);
            q.restoreOnly=only;
            for(int t=-1;t<8;++t){
                for(unsigned m:order[t<0?0:t<4?t:7-t]){
                    q.run(w==1?"single":"parallel",t,m,ids[m],false,place,fifo);
                }
            }
            data.verify(true);
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
