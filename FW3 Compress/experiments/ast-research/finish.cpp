// Restore a single immutable set of 1765 packets. Change only dispatch.
#define CMD_ALL_ACTIVE
#include "core-queue.hpp"
#include "cost-order.hpp"
#ifdef FINISH_ORDER
#include "finish-order.hpp"
#ifdef FINISH_RESERVE
#include <random>
#endif
#endif
using Fn=void(*)(unsigned);
static Fn enable,kernel;
static void setup(unsigned){enable(4);kernel(4);}
static void loadClass(Batch& data,fs::path base){
    size_t pos=0;
    for(unsigned j=0;j<1000;++j){
        char name[32];std::snprintf(name,sizeof name,"%04u.bin",j);
        std::ifstream f(base/name,std::ios::binary|std::ios::ate);
        check(bool(f));size_t n=size_t(f.tellg());f.seekg(0);
        check(n<=data.input.size()-pos && f.read(data.input.data()+pos,n));pos+=n;
    }
    check(pos==data.input.size());
}
static void test(Cores& cpu,Adapter& a,Batch& data,const char* label){
    Context ref(a);setup(0);
    for(size_t i=0;i<data.count;++i){
        auto dst=data.packed.data()+i*capacity;
        auto n=data.len(i);
        auto src=data.input.data()+i*block;
        auto z=data.ticks[i].bytes=ref.pack(src,n,dst);
        ref.restore(dst,z,src,data.decoded.data()+i*block,n);
    }
    data.verify(true);
    Queue q(cpu,a,a,data,unsigned(cpu.all.size()));
    q.baselineId=1765;q.selectCodec=setup;q.restoreOnly=true;
    scheduling::Order order;
    auto schedule=[&](Batch& b,bool encode,unsigned m){
#ifdef FINISH_ORDER
#ifdef FINISH_SHORT
        if(m==3){
            bool active=scheduling::FinishOrder::shortMixed(b.count,cpu.all.size(),[&](size_t i){
                return Input((Byte*)b.packed.data()+i*capacity,b.ticks[i].bytes);
            });
            if(!active){fifo(b,encode,m);return;}
            m=1;
        }
#endif
#ifdef FINISH_RESERVE
        if(m==3){
            scheduling::FinishOrder::reserve(b.order,cpu.all.size(),[&](size_t i){
                return Input((Byte*)b.packed.data()+i*capacity,b.ticks[i].bytes);
            });
            return;
        }
#endif
        if(m>=2){
            scheduling::FinishOrder::prepare(b.order,cpu.all.size(),[&](size_t i){
                return Input((Byte*)b.packed.data()+i*capacity,b.ticks[i].bytes);
            },m==3);
            return;
        }
#endif
        if(!(m&1)){fifo(b,encode,m);return;}
        order.restore(b.order,[&](size_t i){
            auto p=(Byte*)b.packed.data()+i*capacity;
            auto n=b.len(i);
            return n/8+((p[0]!=243 && p[9]==139)?0:std::min(b.ticks[i].bytes,n/2));
        });
    };
#ifdef FINISH_ORDER
    std::vector<unsigned> cpus(cpu.all.size(),64u);
#ifdef FINISH_SHORT
    auto packet=[&](size_t i){
        return Input((Byte*)data.packed.data()+i*capacity,data.ticks[i].bytes);
    };
    size_t sparse=0;
    for(size_t i=0;i<data.count;++i){
        auto p=packet(i);
        sparse+=p.size()>=10 && p[0]==151 && p[9]==139;
    }
    bool use=scheduling::FinishOrder::shortMixed(data.count,cpus.size(),packet);
    auto expected=data.order;
    schedule(data,false,use?1:0);expected=data.order;
    printf("decision,%s,%zu,%zu,%u\n",label,data.count,sparse,unsigned(use));
#endif
    for(int t=-1;t<12;++t)for(unsigned j=0;j<4;++j){
        constexpr unsigned row[]={0,1,3,2};
        unsigned m=(std::max(0,t)+row[j])%4;
        q.run(label,t,m,0,false,cpus,schedule);
#ifdef FINISH_SHORT
        if(m==3)check(data.order==expected);
#endif
        auto copy=data.order;
        std::sort(copy.begin(),copy.end());
        for(size_t i=0;i<data.count;++i)check(copy[i]==i);
    }
#else
    for(int t=-1;t<8;++t)for(unsigned j=0;j<8;++j){
        // Balanced predecessor and position across measured passes.
        unsigned m=(std::max(0,t)+(j&1?(j+1)/2:8-j/2))%8;
        auto cpus=cpu.all;
        if(m&4)cpus.resize(cpu.p.size()+cpu.e.size());
        if(!(m&2))std::fill(cpus.begin(),cpus.end(),64u);
        q.run(label,t,m,0,false,cpus,schedule);
    }
#endif
    data.verify(true);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==3);
    Cores cpu;check(cpu.all.size()==20 && cpu.p.size()==6 && cpu.e.size()==8);
    Adapter a(argv[2]);
    enable=Fn(GetProcAddress(a.lib,"setDuo"));kernel=Fn(GetProcAddress(a.lib,"setDuoKernel"));
    check(enable && kernel);Queue::header();
#ifdef FINISH_SHORT
    // New offsets and mixes. No last partial frame in this sweep.
    const char* names[]={"01-easy","02-medium","03-hard","04-random"};
    for(auto count:{23u,39u,57u,77u,89u,120u}){
        Batch sweep(count*block);
        for(auto mix:{"012","123","0123","01"}){
            char label[40];std::snprintf(label,sizeof label,"%u-%s",count,mix);
            size_t groups=std::strlen(mix);
            for(size_t i=0;i<count;++i){
                // Start at file 1, after the first 200 MB file.
                auto g=mix[i%groups]-'0';
                auto j=i/groups;
                size_t offset=block*j;
                auto dst=sweep.input.data()+i*block;
                size_t left=block;
                for(unsigned k=1;left;++k){
                    char name[32];std::snprintf(name,sizeof name,"%04u.bin",k);
                    std::ifstream f(fs::path(argv[1])/names[g]/name,std::ios::binary|std::ios::ate);
                    check(bool(f));size_t n=size_t(f.tellg());
                    if(n<=offset){offset-=n;continue;}
                    auto take=std::min(left,n-offset);
                    check(bool(f.seekg(offset).read(dst,take)));
                    dst+=take;left-=take;offset=0;
                }
            }
            for(auto& p:sweep.reference)p.clear();
            test(cpu,a,sweep,label);
        }
    }
    return 0;
#endif
#ifndef FINISH_RESERVE
#ifdef FINISH_ORDER
    for(auto group:{"01-easy","02-medium","03-hard","04-random"}){
#else
    for(auto group:{"01-easy","02-medium"}){
#endif
        Batch data(610000000);loadClass(data,fs::path(argv[1])/group);
        test(cpu,a,data,group);
    }
#endif
    {Batch mixed(argv[1],51*block,true);test(cpu,a,mixed,"mixed");}
#ifdef FINISH_ORDER
    { // Replay a different interleaving across all classes.
        Batch batch(146*block);
        const char* groups[]={"01-easy","02-medium","03-hard","04-random"};
        for(size_t i=0;i<batch.count;++i){
            auto g=i%4;
            std::ifstream f(fs::path(argv[1])/groups[g]/"0000.bin",std::ios::binary);
            check(bool(f.seekg((i/4)*block).read(batch.input.data()+i*block,block)));
        }
        test(cpu,a,batch,"four");
#ifdef FINISH_RESERVE
        // Independent order stress cases. Preserve packets and content.
        std::array<unsigned,146> index;
        std::iota(index.begin(),index.end(),0);
        std::sort(index.begin(),index.end(),[](unsigned a,unsigned b){return std::pair(a%4,a)<std::pair(b%4,b);});
        std::mt19937 rng(1790);
        Batch replay(batch.input.size());
        for(auto name:{"cluster","reverse","shuffle"}){
            if(name[0]=='r')std::reverse(index.begin(),index.end());
            if(name[0]=='s')for(unsigned j=146;j>1;--j)std::swap(index[j-1],index[rng()%j]);
            for(size_t j=0;j<index.size();++j)
                std::memcpy(replay.input.data()+j*block,batch.input.data()+index[j]*block,block);
            for(auto& p:replay.reference)p.clear();
            test(cpu,a,replay,name);
            for(size_t j=0;j<index.size();++j)check(replay.reference[j]==batch.reference[index[j]]);
        }
#endif
    }
#endif
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
