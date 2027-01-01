#include "core-queue.hpp"
#include "batch-plan.hpp"
#include "cost-order.hpp"
struct Planner{
    batch::Plan previous;
    scheduling::Order current;
    unsigned width;
    explicit Planner(unsigned n):width(n){}
    void operator()(Batch& data,bool encode,unsigned m){
        auto src=[&](size_t offset,size_t n){return Input((Byte*)data.input.data()+offset,n);};
        auto cost=[&](size_t i){
            auto p=(Byte*)data.packed.data()+i*capacity;
            bool sparse=p[0]!=243 && p[9]==139;
            size_t n=data.len(i);
            if(m<=2)return p[9]==139?n/16:std::min(data.ticks[i].bytes,n/2);
            return sparse?n/8:n/8+std::min(n/2,data.ticks[i].bytes);
        };
        if(m==0){fifo(data,encode,m);return;}
        if(m<=2){
            if(encode)previous.prepare(data.input.size(),width,batch::Policy::weighted,
                [&](size_t off,size_t n){return selectProfile(src(off,n));});
            else previous.restore(width,batch::Policy::weighted,[&](size_t i,batch::Frame){return cost(i);});
            data.order=previous.order;
        }else if(encode){
            current.compress(data.order,[&](size_t i){return src(i*block,data.len(i));},selectProfile);
        }else current.restore(data.order,cost);
    }
};
#ifndef CORE_ORDER_LIBRARY
static void screen(const Cores& cpu,Adapter& a,const fs::path& root,const char* label,size_t n,bool mixed){
    Batch data(root,n,mixed);
    const auto width=unsigned(cpu.all.size());
    const auto physical=cpu.p.size()+cpu.e.size();
    std::vector<unsigned> full(width,64),spread(cpu.all.begin(),cpu.all.begin()+physical),loose(physical,64);
    Queue q(cpu,a,a,data,width);
    Planner plan(width);
    for(int t=-1;t<6;++t)for(unsigned j=0;j<6;++j){
        unsigned m=(j+t+1)%6;
        // Isolate width from ordering. All decode jobs see the same CPU set.
        const auto& enc=m==2 || m==4?spread:m==5?loose:full;
        q.run(label,t,m,0,false,enc,std::ref(plan),&full);
    }
}
int wmain(int argc,wchar_t**argv)try{
    Cores cpu;check(argc==3 && cpu.all.size()==20 && cpu.p.size()==6);
    Adapter a(argv[2]);
    Queue::header();
    screen(cpu,a,argv[1],"short",51*block,false);
    screen(cpu,a,argv[1],"mixed",51*block,true);
    screen(cpu,a,argv[1],"medium",610000000,false);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
#endif
