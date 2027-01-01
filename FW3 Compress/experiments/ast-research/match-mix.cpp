// All policies use a single module, context and reader per worker.
// The externally supplied control seeds exact references outside timing.
#include "core-queue.hpp"
using Fn=void(*)(unsigned);
static Fn enable,kernel,route;
#ifdef READER_COMPARE
constexpr unsigned ids[]={19260,19261,19262,19263};
#elif defined(MASK_COMPARE)
constexpr unsigned ids[]={1894,19091,19092};
#else
constexpr unsigned ids[]={1860,1894,1900};
#endif
static void choose(unsigned id){
    enable(4);kernel(4);
#ifdef READER_COMPARE
    route(id-ids[0]);
#else
    route(id==ids[0]?0:id==ids[1]?1:2);
#endif
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter control(argv[2]),mixed(argv[3]);
    for(auto lib:{control.lib,mixed.lib}){
        enable=Fn(GetProcAddress(lib,"setDuo"));kernel=Fn(GetProcAddress(lib,"setDuoKernel"));
        check(enable && kernel);enable(4);kernel(4);
    }
#ifdef READER_COMPARE
    route=Fn(GetProcAddress(mixed.lib,"selectReader"));check(route!=nullptr);
    constexpr unsigned order[4][4]={{0,1,3,2},{1,2,0,3},{2,3,1,0},{3,0,2,1}};
#else
    route=Fn(GetProcAddress(mixed.lib,"setRoute"));check(route!=nullptr);
    constexpr unsigned order[6][3]={{0,1,2},{1,2,0},{2,0,1},{2,1,0},{0,2,1},{1,0,2}};
#endif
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
#ifdef READER_COMPARE
            std::memcpy(data.packed.data()+j*capacity,raw.data(),raw.size());
            data.ticks[j].bytes=raw.size();
#endif
        }
        for(unsigned w:{1,20}){
            Queue q(cpu,mixed,mixed,data,w);
            q.selectCodec=choose;
            std::vector<unsigned> place(w,w==1?cpu.p.front():64);
#ifdef READER_COMPARE
            q.restoreOnly=true;
            for(int t=-1;t<8;++t){
                for(unsigned m:order[t<0?0:t<4?t:7-t]){
#else
            for(int t=-1;t<(w==1?6:12);++t){
                for(unsigned m:order[t<0?0:t<6?t:11-t]){
#endif
                    q.run(w==1?"single":"parallel",t,m,ids[m],false,place,fifo);
                }
            }
#ifdef READER_COMPARE
            data.verify(true);
#endif
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
