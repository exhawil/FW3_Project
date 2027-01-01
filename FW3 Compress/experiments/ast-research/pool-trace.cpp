// Development traces with the pinned lzbench queue, no reordering.
#include "adapter.hpp"
#include "threadpool.h"
#include <chrono>
#include <array>
#include <span>
#include <bit>
using Byte=unsigned char;
using Input=std::span<const Byte>;
#include "profile.hpp"
#include "wave-input.hpp"
using Clock=std::chrono::steady_clock;
static double ms(Clock::duration d){return std::chrono::duration<double,std::milli>(d).count();}
constexpr size_t stride=GET_COMPRESS_BOUND(block);
struct alignas(64) Record{
    Clock::time_point start,stop;
    unsigned worker,core,finish;
    ULONG64 cycles;
    unsigned long long ns[10]{};
};
struct Worker{
    Context ctx;
    unsigned id;
    Record* events;
    char* original;
    char* restored;
    using Probe=void(*)(unsigned long long*);
    Probe phases;
    Worker(Adapter& api,unsigned i,Record* r,char* a,char* b):ctx(api),id(i),events(r),original(a),restored(b),
        phases(reinterpret_cast<Probe>(GetProcAddress(api.lib,"readPhase"))){}
};
template<bool encode>
static int64_t trace(char* src,size_t n,char* dst,size_t cap,codec_options_t* opt){
    auto& w=*reinterpret_cast<Worker*>(opt->work_mem);
    const size_t index=(encode?src-w.original:dst-w.restored)/block;
    auto& e=w.events[index];
    e.worker=w.id;
    opt->work_mem=w.ctx.opt.work_mem;
    ULONG64 start,stop;
    e.core=GetCurrentProcessorNumber();
    check(QueryThreadCycleTime(GetCurrentThread(),&start));
    e.start=Clock::now();
    const auto result=(encode?w.ctx.a.encode:w.ctx.a.decode)(src,n,dst,cap,opt);
    e.stop=Clock::now();
    check(QueryThreadCycleTime(GetCurrentThread(),&stop));
    e.finish=GetCurrentProcessorNumber();
    e.cycles=stop-start;
    if(w.phases)w.phases(e.ns);
    else std::memset(e.ns,0,sizeof(e.ns));
    return result;
}
static std::array<unsigned,64> efficiency;
static void affinity(unsigned workers){
    DWORD bytes=0;
    GetLogicalProcessorInformationEx(RelationProcessorCore,nullptr,&bytes);
    check(bytes>0);
    std::vector<Byte> buf(bytes);
    check(GetLogicalProcessorInformationEx(RelationProcessorCore,
        reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()),&bytes));
    DWORD_PTR process=0,system=0;
    check(GetProcessAffinityMask(GetCurrentProcess(),&process,&system));
    for(size_t i=0;i<bytes;){
        auto r=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buf.data()+i);
        check(r->Size && r->Processor.GroupCount==1 && r->Processor.GroupMask->Group==0);
        auto mask=r->Processor.GroupMask->Mask;
        while(mask){
            efficiency[std::countr_zero(mask)]=r->Processor.EfficiencyClass;
            mask&=mask-1;
        }
        i+=r->Size;
    }
    DWORD_PTR fast=0,slow=0;
    auto top=*std::max_element(efficiency.begin(),efficiency.end());
    for(unsigned j=0;j<64;++j)(efficiency[j]==top?fast:slow)|=process&(DWORD_PTR(1)<<j);
    auto use=workers==1?process&-process:workers==8?fast:workers==12?slow:process;
    check(std::popcount(use)==workers && SetProcessAffinityMask(GetCurrentProcess(),use));
}
static PROCESS_MEMORY_COUNTERS memory(){
    PROCESS_MEMORY_COUNTERS c{};
    check(K32GetProcessMemoryInfo(GetCurrentProcess(),&c,sizeof(c)));
    return c;
}
static void run(const fs::path& root,unsigned workers,const std::vector<std::unique_ptr<Adapter>>& libs,
                const char* name,size_t total,bool mixed,int rounds){
    const size_t count=(total+block-1)/block;
    Bytes raw(total),out(total),packed(count*stride);
    load(raw,root,mixed);
    std::vector<Bytes> ref(count);
    std::vector<Record> events(count);
    auto size=[&](size_t i){return std::min(block,total-i*block);};
    std::vector<unsigned> route(count);
    for(size_t i=0;i<count;++i)route[i]=selectProfile({(Byte*)raw.data()+i*block,size(i)});
    std::vector<std::unique_ptr<Worker>> tasks;
    std::vector<std::vector<char*>> buffers(libs.size());
    for(size_t m=0;m<libs.size();++m)for(unsigned i=0;i<workers;++i){
        tasks.push_back(std::make_unique<Worker>(*libs[m],i,events.data(),raw.data(),out.data()));
        buffers[m].push_back(reinterpret_cast<char*>(tasks.back().get()));
    }
    ThreadPool pool(workers,count);
    for(int t=-1;t<rounds;++t)for(unsigned j=0;j<libs.size();++j){
        auto m=(j+t+1)%libs.size();
        codec_options_t opt{0,0,buffers[m].front(),1};
        pool.clear();
        for(bool enc:{true,false}){
            if(!enc)std::fill(out.begin(),out.end(),char(0xcd));
            auto before=memory();
            auto start=Clock::now();
            for(size_t i=0;i<count;++i){
                auto input=(Byte*)raw.data()+i*block;
                auto store=(Byte*)packed.data()+i*stride;
                if(enc)pool.enqueue({true,i,input,size(i),store,stride,trace<true>,&opt,&buffers[m]});
                else pool.enqueue({false,i,store,pool.compSizes[i],(Byte*)out.data()+i*block,
                                   size(i),trace<false>,&opt,&buffers[m]});
            }
            auto pushed=Clock::now();
            pool.waitForCompletion();
            auto end=Clock::now();
            auto after=memory();
            if(!enc)check(raw==out);
            for(size_t i=0;i<count;++i){
                auto p=packed.data()+i*stride;
                auto bytes=pool.compSizes[i];
                check(bytes>10 && bytes<=stride);
                if(enc){
                    if(t<0 && j==0)ref[i].assign(p,p+bytes);
                    // Compare byte-preserving parser variants outside the timer.
                    check(ref[i].size()==bytes && !std::memcmp(ref[i].data(),p,bytes));
                }else check(pool.chunkSizes[i]==size(i));
                const auto& e=events[i];
                std::printf("%u,%s,%d,%u,%c,%zu,%zu,%zu,%u,%u,%u,%u,%u,%u,%llu,%.6f,%.6f,%.6f,%.6f,%lu,%zu",
                    workers,name,t,unsigned(m),enc?'e':'d',i,size(i),bytes,route[i],unsigned(Byte(p[0])),
                    e.worker,e.core,e.finish,efficiency[e.core],e.cycles,ms(e.start-start),ms(e.stop-start),
                    ms(pushed-start),ms(end-start),after.PageFaultCount-before.PageFaultCount,after.PeakWorkingSetSize);
                for(auto ns:e.ns)std::printf(",%llu",ns);
                std::puts("");
            }
        }
    }
    std::fflush(stdout);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc>=4);
    unsigned workers=std::stoul(argv[1]);
    affinity(workers);
    std::vector<std::unique_ptr<Adapter>> libs;
    for(int i=3;i<argc;++i)libs.push_back(std::make_unique<Adapter>(argv[i]));
    puts("workers,set,trial,method,op,frame,raw,bytes,route,tag,worker,core,finish,eff,cycles,start,stop,push,wall,faults,peak,parse,entropy,literal,commands,init,hash,hash_out,select,filter,inverse");
    const int rounds=libs.size()==1?3:6;
    run(argv[2],workers,libs,"mixed",51*block,true,rounds);
    run(argv[2],workers,libs,"short",51*block,false,rounds);
    run(argv[2],workers,libs,"medium",610000000,false,rounds);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
