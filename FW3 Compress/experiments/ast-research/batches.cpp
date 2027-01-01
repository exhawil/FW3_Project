#include "adapter.hpp"
#include "batch-plan.hpp"
#include <barrier>
#include <chrono>
#include <span>
#include <string>
using Byte=unsigned char;
using Input=std::span<const Byte>;
#include "profile.hpp"
#include "wave-input.hpp"
using Clock=std::chrono::steady_clock;
using batch::Policy;
static double ms(Clock::duration t){return std::chrono::duration<double,std::milli>(t).count();}
struct alignas(64) WorkerTime {double busy;Clock::time_point last;};
struct Result {double wall,prep,busy,tail;};
static void run(Adapter& api,const fs::path& base,const char* label,size_t total,bool mixed,unsigned workers){
    const size_t maximum=4*((total+block-1)/block);
    Bytes input(total),output(total),packed(total+total/8+64*maximum);
    load(input,base,mixed);
    std::vector<int64_t> sizes(maximum);
    std::vector<WorkerTime> times(workers);
    batch::Plan plan;
    std::barrier gate(workers+1);
    std::atomic<size_t> cursor{0};
    enum Job {encode,decode,stop} job=encode;
    auto ptr=[&](size_t i){
        size_t at=plan.frames[i].offset;
        return packed.data()+at+at/8+64*i;
    };
    auto worker=[&](unsigned w){
        Context ctx(api);
        gate.arrive_and_wait();
        for(;;){
            gate.arrive_and_wait();
            if(job==stop)return;
            const auto begin=Clock::now();
            for(;;){
                const auto j=cursor.fetch_add(1,std::memory_order_relaxed);
                if(j>=plan.order.size())break;
                size_t i=plan.order[j];
                auto f=plan.frames[i];
                if(job==encode){
                    auto cap=f.length+f.length/8+64;
                    auto n=api.encode(input.data()+f.offset,f.length,ptr(i),cap,&ctx.opt);
                    check(n>10 && size_t(n)<=cap);
                    sizes[i]=n;
                }else check(api.decode(ptr(i),sizes[i],output.data()+f.offset,f.length,&ctx.opt)==int64_t(f.length));
            }
            auto end=Clock::now();
            times[w]={ms(end-begin),end};
            gate.arrive_and_wait();
        }
    };
    std::vector<std::thread> pool;
    for(unsigned i=0;i<workers;++i)pool.emplace_back(worker,i);
    gate.arrive_and_wait();
    auto measure=[&](Job task,Policy policy){
        job=task;
        if(task==decode)std::fill(output.begin(),output.end(),char(0xcd));
        auto start=Clock::now();
        cursor.store(0,std::memory_order_relaxed);
        if(task==encode){
            plan.prepare(total,workers,policy,[&](size_t off,size_t n){
                return selectProfile({reinterpret_cast<const Byte*>(input.data()+off),n});
            });
        }else plan.restore(workers,policy,[&](size_t i,batch::Frame f){
            return Byte(ptr(i)[9])==139?f.length/16:std::min(size_t(sizes[i]),f.length/2);
        });
        auto dispatch=Clock::now();
        gate.arrive_and_wait();gate.arrive_and_wait();
        auto end=Clock::now();
        double busy=0,last=0,sum=0;
        for(auto t:times){
            busy+=t.busy;sum+=ms(t.last-start);
            last=std::max(last,ms(t.last-start));
        }
        return Result{ms(end-start),ms(dispatch-start),busy/workers,last-sum/workers};
    };
    std::vector<Bytes> ref;
    constexpr unsigned count=6;
    for(int t=-1;t<int(count);++t)for(unsigned k=0;k<count;++k){
        const unsigned m=(k+t+1)%count;
        auto policy=Policy(m);
        auto e=measure(encode,policy);
        auto d=measure(decode,policy);
        check(output==input);
        size_t raw=0,n=0;
        if(t<0 && !m)ref.resize(plan.frames.size());
        bool same=ref.size()==plan.frames.size();
        for(size_t i=0;i<plan.frames.size();++i){
            check(raw==plan.frames[i].offset);
            raw+=plan.frames[i].length;
            n+=sizes[i];
            if(t<0 && !m)ref[i].assign(ptr(i),ptr(i)+sizes[i]);
            if(same)check(ref[i].size()==size_t(sizes[i]) && !std::memcmp(ref[i].data(),ptr(i),sizes[i]));
        }
        check(raw==total);
        std::printf("%s,%u,%d,%u,%zu,%zu,%zu,%d,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
            label,workers,t,m,plan.frames.size(),raw,n,same?1:0,
            e.wall,e.prep,e.busy,e.tail,d.wall,d.prep,d.busy,d.tail);
    }
    job=stop;gate.arrive_and_wait();
    for(auto& t:pool)t.join();
    fflush(stdout);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);Adapter api(argv[1]);
    unsigned w=std::stoul(argv[3]);check(w>=1 && w<=20);
    puts("set,workers,trial,policy,frames,raw,bytes,same,enc,eprep,ebusy,etail,dec,dprep,dbusy,dtail");
    run(api,argv[2],"short",51*block,false,w);
    run(api,argv[2],"mixed",51*block,true,w);
    run(api,argv[2],"medium",610000000,false,w);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
