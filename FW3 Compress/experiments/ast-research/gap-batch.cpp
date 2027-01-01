// Differential benchmark. All candidates must reproduce the same complete
// packets as the control. One resident copy of each reference frame.
#include "core-queue.hpp"
#ifdef GAP_WORKERS
#include "gap-workers.hpp"
#endif
using Fn=void(*)(unsigned);
#ifdef KERNEL_COMPARE
static Fn configure[4][4];
static unsigned policy;
static void selectCodec(unsigned){
    for(auto& f:configure){f[0](4);f[1](4);f[2](5);f[3](policy);}
}
#else
static Fn duo,kernel,cluster,moveGap;
#ifdef GAP_FIXED
static Fn originalDuo,originalKernel,originalCluster;
#endif
static unsigned policy;
static void selectCodec(unsigned id){
    duo(4);kernel(4);cluster(policy);
#ifdef GAP_FIXED
    originalDuo(4);originalKernel(4);originalCluster(policy);
#else
    moveGap(id%10);
#endif
}
#endif
int wmain(int argc,wchar_t** argv)try{
#if defined(GAP_STRESS) || defined(GAP_REGRESS)
    check(argc==6);
#elif defined(GAP_FILES)
    check(argc>5);
#else
    check(argc==5);
#endif
    Adapter old(argv[2]),mixed(argv[3]);
    policy=std::stoul(argv[4]);check(policy==13 || policy==18);
    auto get=[](Adapter& a,const char* name){
        auto f=Fn(GetProcAddress(a.lib,name));check(f);return f;
    };
#ifdef KERNEL_COMPARE
    Adapter classic(L"duo2022.dll"),fixed(L"duo2021.dll");
    Queue::modules[0]=&classic;Queue::modules[1]=&fixed;
    unsigned index=0;
    for(auto a:{&old,&mixed,&classic,&fixed}){
        unsigned k=0;
        for(auto name:{"setDuo","setDuoKernel","setLiteral","setCluster"})
            configure[index][k++]=get(*a,name);
        ++index;
    }
    selectCodec(1981);
#else
    get(old,"setDuo")(4);get(old,"setDuoKernel")(4);get(old,"setCluster")(policy);
    duo=get(mixed,"setDuo");kernel=get(mixed,"setDuoKernel");cluster=get(mixed,"setCluster");
#ifdef GAP_FIXED
    originalDuo=get(old,"setDuo");originalKernel=get(old,"setDuoKernel");originalCluster=get(old,"setCluster");
#else
    moveGap=get(mixed,"setGapMove");
#endif
#endif
    Cores cpu;check(cpu.all.size()==20);
#ifndef GAP_BALANCED
    Context ref(old);
#endif
#ifdef GAP_STRESS
    const auto layout=std::stoul(argv[5]);check(layout<=2);
    Batch data(block*128);
    for(auto kind:{0u,1u}){
        auto dir=fs::path(argv[1])/(kind?"02-medium":"04-random");
        std::ifstream file;
        size_t left=0;
        unsigned index=0;
        for(size_t j=0;j<data.count;++j){
            bool heavy=layout==1?j%4==3:layout==2 && j>=96;
            if(heavy!=bool(kind))continue;
            for(size_t pos=0;pos<block;){
                if(!left){
                    char part[32];std::snprintf(part,sizeof(part),"%04u.bin",index++);
                    file=std::ifstream(dir/part,std::ios::binary);left=fs::file_size(dir/part);
                }
                auto take=std::min(block-pos,left);
                check(bool(file.read(data.input.data()+block*j+pos,take)));left-=take;pos+=take;
            }
        }
    }
#elif defined(GAP_FILES)
    std::vector<size_t> lengths;
    for(int i=5;i<argc;++i){
        auto n=fs::file_size(argv[i]);check(n && n<=128*1024*1024);
        while(n){auto take=std::min<size_t>(n,block);lengths.push_back(take);n-=take;}
    }
    Batch data(lengths.size()*block);
    data.fileLengths=lengths;
    std::fill(data.input.begin(),data.input.end(),char(0xcd));
    size_t j=0;
    for(int i=5;i<argc;++i){
        std::ifstream f(argv[i],std::ios::binary);auto n=fs::file_size(argv[i]);
        while(n){
            check(j<lengths.size() && lengths[j]<=n && f.read(data.input.data()+j*block,lengths[j]));
            n-=lengths[j++];
        }
    }
    check(j==data.count);
#else
    Batch data(610000000);
    size_t at=0;
    for(unsigned i=0;i<1000;++i){
        char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);
#ifdef GAP_REGRESS
        auto path=fs::path(argv[1])/argv[5]/part;
#else
        auto path=fs::path(argv[1])/"03-hard"/part;
#endif
        size_t n=fs::file_size(path);std::ifstream f(path,std::ios::binary);
        check(n<=data.input.size()-at && f.read(data.input.data()+at,n));at+=n;
    }
    check(at==data.input.size());
#endif
#ifdef GAP_BALANCED
    // The context count selects the flat-data write policy. Destroy the
    // staging context before creating either set of timed workers.
    {
    Context ref(old);
#endif
    for(size_t j=0;j<data.count;++j){
        auto p=data.input.data()+block*j,buf=data.packed.data()+capacity*j;
        auto n=data.len(j);
        auto z=ref.pack(p,n,buf);
        ref.restore(buf,z,p,data.decoded.data()+block*j,n);
        data.ticks[j].bytes=z;
    }
    data.verify(true);
#ifdef GAP_BALANCED
    }
#endif
#ifdef GAP_REGRESS
    printf("group,%s\n",fs::path(argv[5]).string().c_str());
#elif defined(GAP_STRESS)
    printf("group,0%lu-stress\n",layout+6);
#elif defined(GAP_FILES)
    puts("group,05-packages");
#else
    puts("group,03-hard");
#endif
    Queue::header();
    constexpr unsigned order[4][4]={{0,1,3,2},{1,2,0,3},{2,3,1,0},{3,0,2,1}};
#ifdef GAP_WORKERS
    for(unsigned w:{20}){
#elif defined(GAP_SCALING)
    for(unsigned w:{1,2,4,8,12,16,20}){
#else
    for(unsigned w:{1,20}){
#endif
#ifdef GAP_FIXED
        Queue q(cpu,old,mixed,data,w);q.baselineId=1981;
#else
        Queue q(cpu,mixed,mixed,data,w);
#endif
        q.selectCodec=selectCodec;
        std::vector<unsigned> place(w,w==1?cpu.p.front():64);
#if defined(GAP_WORKERS)
        q.restoreOnly=true;
        unsigned actual=0;
        auto plan=[&](Batch& b,bool encode,unsigned mode,std::vector<unsigned>& lanes){
            check(!encode);
            fifo(b,encode,mode);
            gap_workers::Share share;
            if(mode)for(size_t i=0;i<b.count;++i)
                share.add(reinterpret_cast<const Byte*>(b.packed.data()+i*capacity),b.ticks[i].bytes,b.len(i));
            actual=share.width(mode,w,unsigned(cpu.p.size()+cpu.e.size()),b.count);
#ifdef GAP_DUAL
            actual=share.width(mode?3:0,w,unsigned(cpu.p.size()+cpu.e.size()),b.count);
            q.sparseWorkers=0;
            if(mode>=2 && actual<w){
                q.sparseWorkers=actual;
                q.preferSparse=mode==3;
                auto split=std::partition(b.order.begin(),b.order.end(),[&](size_t i){
                    const auto* p=reinterpret_cast<const Byte*>(b.packed.data()+i*capacity);
                    return b.ticks[i].bytes<13 || p[0]!=151 || (p[9]!=139 && p[9]!=244);
                });
                q.sparseStart=size_t(split-b.order.begin());
                q.sparseCursor.store(q.sparseStart,std::memory_order_relaxed);
                actual=w;
            }
#endif
            lanes.resize(actual);
        };
        for(int t=-1;t<12;++t)for(unsigned m:order[t<0?0:t%4]){
            q.run("shared",t,m,1989,false,place,plan);
            printf("width,%d,%u,%u\n",t,m,actual);data.verify(true);
        }
#elif defined(GAP_SCALING) && defined(GAP_FIXED)
        q.restoreOnly=true;
        auto label=std::string("w")+std::to_string(w);
        for(int t=-1;t<6;++t)for(unsigned k:{0,1}){
            unsigned m=t<=0?k:k^(t&1);
            q.run(label.c_str(),t,m,m?1989:0,false,place,fifo);
            data.verify(true);
        }
#elif defined(KERNEL_COMPARE)
        constexpr unsigned ids[]={1981,1989,2022,2021};
        for(int t=-1;t<4;++t)for(unsigned m:order[t<0?0:t])
            q.run(w==1?"single":"parallel",t,m,ids[m],false,place,fifo);
#elif defined(GAP_FIXED)
        for(int t=-1;t<8;++t)for(unsigned k:{0,1}){
            unsigned m=t<=0?k:k^(t&1);
            q.run(w==1?"single":"parallel",t,m,m?1989:0,false,place,fifo);
        }
#else
        for(int t=-1;t<8;++t)for(unsigned m:order[t<0?0:t<4?t:7-t]){
#ifdef GAP_SWEEP
            constexpr unsigned start=199600;
#else
            constexpr unsigned start=198700;
#endif
            q.run(w==1?"single":"parallel",t,m,start+10*(policy==13)+m,false,place,fifo);
        }
#endif
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
