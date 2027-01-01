// Diagnostic using the pinned lzbench queue. No codec tuning in this driver.
#define STREAM_LIBRARY
#include "pair-stream.cpp"
#include "threadpool.h"
#include "wave-input.hpp"
namespace workers {
constexpr unsigned maxSteps=8;
constexpr size_t maxHeader=1+2*maxSteps*(3+2*256);
constexpr bool wide=true;
// All mutable data touched by the shared lift routines is per worker.
// pairs(), sorted(), get16() and put16() are pure helpers.
alignas(64) static thread_local Byte nextMap[65536+4],backMap[65536+4],model[maxHeader];
alignas(64) static thread_local Byte laneA[maxLit+64],laneB[maxLit+64];
alignas(64) static thread_local Byte mapA[65536+4],mapB[65536+4];
static thread_local Count histogram[256],global;
static thread_local unsigned layers,steps,splitBlocks,policy,seen;
static thread_local size_t header;
static thread_local bool waiting,failed;
#include "lift-core.hpp"
struct Task{
    Context ctx;
    unsigned method;
    Setter hook;
    Install lane;
    char* origin;
    size_t* offsets;
    Task(Adapter& a,unsigned m,char* p,size_t* o):ctx(a),method(m),
        hook(reinterpret_cast<Setter>(GetProcAddress(a.lib,"setSequenceHook"))),
        lane(reinterpret_cast<Install>(GetProcAddress(a.lib,"setLaneHook"))),
        origin(p),offsets(o){check(!m || (hook && lane));}
};
static int64_t pack(char* src,size_t n,char* dst,size_t cap,codec_options_t* opt){
    auto& task=*reinterpret_cast<Task*>(opt->work_mem);
    auto index=(src-task.origin)/block;
    bool active=task.method!=0;
    check(cap>=capacity+maxHeader);
    if(active){
        layers=0;policy=task.method;seen=0;waiting=true;header=1;model[0]=0;
        task.hook(lift);
    }
    auto p=dst+maxHeader;
    auto bytes=task.ctx.pack(src,n,p);
    if(active)task.hook(nullptr);
    check(!failed && header<=maxHeader);
    auto prefixBytes=active?header:0;
    if(active)std::memcpy(p-prefixBytes,model,prefixBytes);
    task.offsets[index]=maxHeader-prefixBytes;
    return bytes+prefixBytes;
}
static int64_t restore(char* src,size_t n,char* dst,size_t cap,codec_options_t* opt){
    auto& task=*reinterpret_cast<Task*>(opt->work_mem);
    size_t off=0;
    if(task.method){
        off=parse((Byte*)src,n);
        check(off<n);
        if(layers)task.lane(undo);
    }
    auto got=task.ctx.a.decode(src+off,n-off,dst,cap,&task.ctx.opt);
    if(task.method && layers)task.lane(nullptr);
    return got;
}
static void run(int argc,wchar_t**argv){
    check(argc==5 || (argc==6 && std::wstring_view(argv[5])==L"--select"));
    const bool select=argc==6;
    const std::array<unsigned,3> methods={0,select?4u:3u,select?10u:4u};
    unsigned workers=std::stoul(argv[4]);
    DWORD_PTR allowed=0,system=0;
    check(GetProcessAffinityMask(GetCurrentProcess(),&allowed,&system));
    check((workers==1 || workers==20) && std::popcount(allowed)>=workers);
    check(SetProcessAffinityMask(GetCurrentProcess(),workers==1?1:0xfffff));
    verifyLift();
    Adapter a(argv[2]),l(argv[3]);
    constexpr size_t total=610000000,count=(total+block-1)/block,stride=capacity+((maxHeader+63)/64)*64;
    Bytes raw(total),out(total),packed(count*stride);
    load(raw,argv[1],false);
    std::array<size_t,count> offsets{};
    std::vector<std::unique_ptr<Task>> tasks;
    std::vector<char*> bufs[3];
    for(unsigned mode=0;mode<3;++mode)for(unsigned i=0;i<workers;++i){
        tasks.push_back(std::make_unique<Task>(mode?l:a,methods[mode],raw.data(),offsets.data()));
        bufs[mode].push_back((char*)tasks.back().get());
    }
    ThreadPool pool(workers,count);
    puts("workers,trial,mode,frame,raw,packed,prefix,encode_us,decode_us,peak");
    for(int t=-1;t<6;++t)for(unsigned j=0;j<3;++j){
        auto m=(j+t+1)%3;
        codec_options_t opt{0,0,bufs[m].front(),1};
        pool.clear();
        double times[2]{};
        for(unsigned op=0;op<2;++op){
            if(op)std::fill(out.begin(),out.end(),char(0xcd));
            auto start=Clock::now();
            for(size_t i=0;i<count;++i){
                auto n=std::min(block,total-block*i);
                auto p=(Byte*)packed.data()+stride*i;
                if(!op)pool.enqueue({true,i,(Byte*)raw.data()+block*i,n,p,stride,pack,&opt,&bufs[m]});
                else pool.enqueue({false,i,p+offsets[i],pool.compSizes[i],(Byte*)out.data()+block*i,n,restore,&opt,&bufs[m]});
            }
            pool.waitForCompletion();
            times[op]=us(Clock::now()-start);
        }
        check(out==raw);
        PROCESS_MEMORY_COUNTERS memory{};
        check(K32GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof(memory)));
        for(size_t i=0;i<count;++i){
            auto n=std::min(block,total-block*i);
            check(pool.chunkSizes[i]==n && pool.compSizes[i]>10 && pool.compSizes[i]<=stride-offsets[i]);
            printf("%u,%d,%u,%zu,%zu,%zu,%zu,%.2f,%.2f,%zu\n",workers,t,methods[m],i,n,
                   size_t(pool.compSizes[i]),maxHeader-offsets[i],times[0],times[1],memory.PeakWorkingSetSize);
        }
        std::fflush(stdout);
    }
}
}
#ifndef LIFT_POOL_LIBRARY
int wmain(int argc,wchar_t**argv)try{
    workers::run(argc,argv);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
#endif
