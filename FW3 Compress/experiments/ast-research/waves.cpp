// Time the frozen adapter with an independent worker queue. Results
// describe these batches, not the external lzbench queue.
#include "adapter.hpp"
#include <array>
#include <barrier>
#include <chrono>
#include <numeric>
#include <span>
#include <string>
using Byte=unsigned char;
using Input=std::span<const Byte>;
#include "profile.hpp"
using Clock=std::chrono::steady_clock;
static double ms(Clock::duration dt){return std::chrono::duration<double,std::milli>(dt).count();}
struct alignas(64) Event{
    unsigned worker,core,finishCore;
    Clock::time_point start,end;
    size_t bytes;
};
enum Policy {fifo,cyclic,estimated};
static unsigned price(Input data){
    const auto profile=selectProfile(data);
    return profile==74?3:profile==77?2:1;
}
#include "wave-input.hpp"
static void run(Adapter& api,const fs::path& base,unsigned workers,const char* label,size_t total,bool mix,bool extended){
    const size_t frames=(total+block-1)/block;
    Bytes data(total),out(total),packed(frames*capacity);
    load(data,base,mix);
    std::vector<Bytes> reference(frames);
    std::vector<size_t> order(frames),cost(frames);
    std::vector<Event> events(frames);
    std::vector<unsigned> route(frames);
    auto len=[&](size_t i){return std::min(block,total-i*block);};
    auto input=[&](size_t i){return Input(reinterpret_cast<Byte*>(data.data()+i*block),len(i));};
    for(size_t i=0;i<frames;++i)route[i]=selectProfile(input(i));
    std::barrier ready(workers+1);
    std::atomic<size_t> cursor{0};
    enum Action {encode,decode,stop} job=encode;
    Policy policy=fifo;
    auto worker=[&](unsigned id){
        Context ctx(api);
        ready.arrive_and_wait();
        for(;;){
            ready.arrive_and_wait();
            if(job==stop)break;
            size_t local=id;
            for(;;){
                size_t slot=policy==cyclic?local:cursor.fetch_add(1,std::memory_order_relaxed);
                if(slot>=frames)break;
                local+=workers;
                auto i=order[slot];
                auto& e=events[i];
                char* buf=packed.data()+capacity*i;
                e.worker=id;e.core=GetCurrentProcessorNumber();
                e.start=Clock::now();
                if(job==encode)e.bytes=ctx.pack(data.data()+i*block,len(i),buf);
                else check(api.decode(buf,e.bytes,out.data()+i*block,len(i),&ctx.opt)==int64_t(len(i)));
                e.end=Clock::now();e.finishCore=GetCurrentProcessorNumber();
            }
            ready.arrive_and_wait();
        }
    };
    std::vector<std::thread> pool;
    for(unsigned id=0;id<workers;++id)pool.emplace_back(worker,id);
    ready.arrive_and_wait();
    auto measure=[&](Action task,int trial){
        job=task;
        if(job==decode)std::fill(out.begin(),out.end(),char(0xcd));
        auto start=Clock::now();
        cursor.store(0,std::memory_order_relaxed);
        std::iota(order.begin(),order.end(),size_t{});
        if(policy==estimated){
            for(size_t i=0;i<frames;++i){
                if(job==encode)cost[i]=price(input(i))*len(i);
                else cost[i]=packed[i*capacity+9]==char(139)?0:std::min(events[i].bytes,len(i)/2);
            }
            std::stable_sort(order.begin(),order.end(),[&](size_t a,size_t b){return cost[a]>cost[b];});
        }
        auto dispatch=Clock::now();
        ready.arrive_and_wait();ready.arrive_and_wait();
        auto finish=Clock::now();
        if(job==decode)check(data==out);
        PROCESS_MEMORY_COUNTERS counters{};
        check(K32GetProcessMemoryInfo(GetCurrentProcess(),&counters,sizeof(counters)));
        for(size_t slot=0;slot<frames;++slot){
            auto i=order[slot];
            const auto& e=events[i];
            if(job==encode){
                auto* buf=packed.data()+i*capacity;
                if(trial<0)reference[i].assign(buf,buf+e.bytes);
                else check(e.bytes==reference[i].size() && !std::memcmp(buf,reference[i].data(),e.bytes));
            }
            printf("%u,%s,%d,%u,%c,%zu,%zu,%zu,%zu,%u,%u,%u,%u,%.6f,%.6f,%.6f,%.6f,%zu\n",
                workers,label,trial,unsigned(policy),task==encode?'e':'d',slot,i,len(i),e.bytes,
                route[i],e.worker,e.core,e.finishCore,ms(dispatch-start),ms(e.start-start),ms(e.end-start),
                ms(finish-start),counters.PeakWorkingSetSize);
        }
    };
    const int methods=extended?3:1;
    for(int trial=-1;trial<3;++trial){
        for(int j=0;j<(trial<0?1:methods);++j){
            policy=Policy((j+trial+1)%methods);
            measure(encode,trial);measure(decode,trial);
        }
    }
    job=stop;ready.arrive_and_wait();
    for(auto& t:pool)t.join();
    fflush(stdout);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==4);
    Adapter api(argv[1]);
    unsigned w=std::stoul(argv[3]);check(w>0 && w<=20);
    puts("workers,set,trial,policy,op,slot,id,raw,bytes,profile,worker,cpu,last_cpu,prep_ms,start_ms,end_ms,wall_ms,peak_ws");
    run(api,argv[2],w,"short",51*block,false,w==20);
    run(api,argv[2],w,"mixed",51*block,true,w==20);
    run(api,argv[2],w,"medium",610000000,false,w==20);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
