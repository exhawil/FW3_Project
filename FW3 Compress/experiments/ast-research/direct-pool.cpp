// Compare immutable packed frames on the same queue. All raw literal
// sources stay read-only. Direct access is granted by the decoder only.
#define LIFT_POOL_LIBRARY
#include "lift-pool.cpp"
namespace workers {
#include "inverse-pairs.hpp"
using Direct=void(*)(Byte*,size_t);
using SetDirect=void(*)(Direct);
struct Counters{size_t touched=0,copied=0,split=0;};
static thread_local Counters count;
static void noop(Byte*,size_t n){count.touched+=n;}
static void inplace(Byte* p,size_t n){
    count.touched+=n;
    if(layers==2 && n)applyPairs(p+1,p+1,n-1,backMap);
    applyPairs(p,p,n,mapB);
}
static Byte* plain(const Byte* a,size_t n,const Byte* b,size_t k)noexcept{
    if(n>maxLit || k>maxLit-n)return nullptr;
    count.copied+=n+k;count.split+=k!=0;
    std::memcpy(laneB,a,n);
    if(k)std::memcpy(laneB+n,b,k);
    std::memset(laneB+n+k,0,64);return laneB;
}
static Byte* mapped(const Byte* a,size_t n,const Byte* b,size_t k)noexcept{
    count.copied+=n+k;count.split+=k!=0;
    return undo(a,n,b,k);
}
struct Work{
    Context original,trial;
    Install set;
    SetDirect direct;
    unsigned m=0;
    char* output;
    Counters* stats;
    Work(Adapter& a,Adapter& l,char* p,Counters* c):original(a),trial(l),
      set(reinterpret_cast<Install>(GetProcAddress(l.lib,"setLaneHook"))),
      direct(reinterpret_cast<SetDirect>(GetProcAddress(l.lib,"setDirectHook"))),
      output(p),stats(c){check(set && direct);}
};
static int64_t decodeJob(char* src,size_t n,char* out,size_t cap,codec_options_t* opt){
    auto& w=*reinterpret_cast<Work*>(opt->work_mem);
    auto& ctx=w.m?w.trial:w.original;
    count={};
    const auto off=w.m>=4?parse((Byte*)src,n):0;
    const bool enabled=w.m>=2 && (w.m<4 || layers);
    if(enabled){
        w.set(w.m>=4?mapped:plain);
        if(w.m&1)w.direct(w.m>=4?inplace:noop);
    }
    auto got=ctx.a.decode(src+off,n-off,out,cap,&ctx.opt);
    if(enabled){
        if(w.m&1)w.direct(nullptr);
        w.set(nullptr);
    }
    w.stats[(out-w.output)/block]=count;
    return got;
}
struct Frozen{
    size_t size;
    Byte* p;
    explicit Frozen(size_t n):size(n),p((Byte*)VirtualAlloc(nullptr,n,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE)){check(p);}
    Frozen(const Frozen&)=delete;
    void seal(){DWORD old;check(VirtualProtect(p,size,PAGE_READONLY,&old));}
    ~Frozen(){VirtualFree(p,0,MEM_RELEASE);}
};
struct Frame{
    size_t at[2],bytes[2],raw;
};
static void compare(int argc,wchar_t**argv){
    check(argc==5);
    unsigned width=std::stoul(argv[4]);
    check((width==1 || width==20) && SetProcessAffinityMask(GetCurrentProcess(),width==1?1:0xfffff));
    checkKernels();
    Adapter a(argv[2]),l(argv[3]);
    constexpr size_t total=610000000,frames=(total+block-1)/block;
    Bytes raw(total),out(total);
    load(raw,argv[1],false);
    std::array<Frame,frames> f{};
    std::array<Counters,frames> stats{};
    Frozen store(2*frames*(capacity+maxHeader));
    size_t at=0;
    {
        size_t offset[1]{};
        Task original(a,0,raw.data(),offset),trial(l,4,raw.data(),offset);
        Bytes temp(capacity+maxHeader);
        for(size_t i=0;i<frames;++i){
            auto p=raw.data()+i*block;
            f[i].raw=std::min(block,total-i*block);
            for(unsigned m=0;m<2;++m){
                auto& job=m?trial:original;
                job.origin=p;
                codec_options_t opt{0,0,(char*)&job,1};
                auto bytes=pack(p,f[i].raw,temp.data(),temp.size(),&opt);
                check(bytes>10 && size_t(bytes)<=store.size-at);
                std::memcpy(store.p+at,temp.data()+offset[0],bytes);
                f[i].at[m]=at;f[i].bytes[m]=bytes;at+=bytes;
            }
        }
        store.seal();
    }
    std::vector<std::unique_ptr<Work>> jobs;
    std::vector<char*> handles;
    for(unsigned j=0;j<width;++j){
        jobs.push_back(std::make_unique<Work>(a,l,out.data(),stats.data()));
        handles.push_back((char*)jobs.back().get());
    }
    ThreadPool pool(width,frames);
    puts("workers,trial,mode,frame,raw,packed,direct,fallback,split,decode_us,peak");
    for(int t=-1;t<6;++t)for(unsigned j=0;j<6;++j){
        auto m=(j+t+1)%6;
        for(auto& job:jobs)job->m=m;
        codec_options_t opt{0,0,handles.front(),1};
        pool.clear();std::fill(out.begin(),out.end(),char(0xcd));
        const auto start=Clock::now();
        for(size_t i=0;i<frames;++i){
            auto& r=f[i];
            pool.enqueue({false,i,store.p+r.at[m>=4],r.bytes[m>=4],(Byte*)out.data()+i*block,r.raw,decodeJob,&opt,&handles});
        }
        pool.waitForCompletion();
        const auto elapsed=us(Clock::now()-start);
        check(out==raw);
        PROCESS_MEMORY_COUNTERS memory{};
        check(K32GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof(memory)));
        for(size_t i=0;i<frames;++i){
            check(pool.chunkSizes[i]==f[i].raw);
            printf("%u,%d,%u,%zu,%zu,%zu,%zu,%zu,%zu,%.2f,%zu\n",width,t,m,i,f[i].raw,f[i].bytes[m>=4],
                    stats[i].touched,stats[i].copied,stats[i].split,elapsed,memory.PeakWorkingSetSize);
        }
        std::fflush(stdout);
    }
}
}
int wmain(int argc,wchar_t**argv)try{
    workers::compare(argc,argv);return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
