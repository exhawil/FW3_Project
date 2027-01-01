#pragma once
#include "adapter.hpp"
#include <array>
#include <bit>
#include <barrier>
#include <chrono>
#include <numeric>
#include <span>
using Clock=std::chrono::steady_clock;
using Byte=unsigned char;
using Input=std::span<const Byte>;
#include "profile.hpp"
#include "wave-input.hpp"
#ifdef BALANCE_POOL
#include "balance-tail.hpp"
#endif
static double ms(Clock::duration t){return std::chrono::duration<double,std::milli>(t).count();}
struct Cores{
    std::vector<unsigned> p,s,e,all;
    std::array<unsigned,64> physical{},efficiency{};
    Cores(){
        DWORD size=0;
        GetLogicalProcessorInformationEx(RelationProcessorCore,nullptr,&size);
        check(size>0);
        std::vector<Byte> bytes(size);
        check(GetLogicalProcessorInformationEx(RelationProcessorCore,
            reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(bytes.data()),&size));
        DWORD_PTR allowed=0,system=0;
        check(GetProcessAffinityMask(GetCurrentProcess(),&allowed,&system));
        unsigned id=0;
        for(unsigned i=0;i<size;++id){
            auto r=reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(bytes.data()+i);
            check(r->Size && r->Processor.GroupCount==1 && !r->Processor.GroupMask->Group);
            auto bits=r->Processor.GroupMask->Mask&allowed;
            auto count=std::popcount(bits);
            check(count<=2);
            for(int j=0;j<count;++j){
                unsigned cpu=std::countr_zero(bits);
                bits&=bits-1;
                efficiency[cpu]=r->Processor.EfficiencyClass;physical[cpu]=id;
                (count==1?e:j==0?p:s).push_back(cpu);
            }
            i+=r->Size;
        }
        all=p;
        all.insert(all.end(),e.begin(),e.end());
        all.insert(all.end(),s.begin(),s.end());
    }
    void show(){
        puts("cpu,core,eff,role");
        for(auto cpu:all)printf("%u,%u,%u,%c\n",cpu,physical[cpu],efficiency[cpu],
            std::find(p.begin(),p.end(),cpu)!=p.end()?'p':std::find(s.begin(),s.end(),cpu)!=s.end()?'s':'e');
    }
};
struct alignas(64) Tick{
#ifdef ROUTE_DIAG
    uint64_t route[12]{};
#endif
    size_t bytes=0;
    unsigned thread=0,first=0,last=0;
    ULONG64 cycles=0;
#ifdef SCOUT_HYBRID
    unsigned used=0;
#endif
    Clock::time_point start,stop;
};
struct Batch{
    size_t count;
    Bytes input,packed,decoded;
    std::vector<Bytes> reference;
    std::vector<Tick> ticks;
    std::vector<size_t> order;
    explicit Batch(size_t n):count((n+block-1)/block),
        input(n),packed(count*capacity),decoded(n),reference(count),ticks(count),order(count){
        std::iota(order.begin(),order.end(),0);
    }
    Batch(const fs::path& base,size_t n,bool mixed=false):Batch(n){load(input,base,mixed);}
#ifdef GAP_FILES
    std::vector<size_t> fileLengths;
    size_t len(size_t i)const{return fileLengths[i];}
#else
    size_t len(size_t i)const{return std::min(block,input.size()-i*block);}
#endif
    void verify(bool encode){
        if(!encode){check(decoded==input);return;}
        for(size_t i=0;i<count;++i){
            auto p=packed.data()+capacity*i;
            auto n=ticks[i].bytes;
            auto& old=reference[i];
            if(old.empty())old.assign(p,p+n);
            else check(old.size()==n && !std::memcmp(old.data(),p,n));
        }
    }
};
struct Queue{
#ifdef READER_MODULES
    inline static Adapter* modules[2];
#endif
    const Cores& topology;
    Adapter& a;
    Adapter& b;
    Batch& data;
    std::barrier<> sync;
    std::vector<std::thread> pool;
    std::vector<unsigned> placement;
#ifdef BALANCE_POOL
    const balance::TailOrder* tail=nullptr;
#endif
    alignas(64) std::atomic<size_t> cursor{0};
#ifdef GAP_DUAL
    alignas(64) std::atomic<size_t> sparseCursor{0};
    size_t sparseStart=0;
    unsigned sparseWorkers=0;
    bool preferSparse=false;
#endif
    bool exit=false,encode=true,cyclic=false;
    unsigned codec=0;
    unsigned baselineId=573;
    bool restoreOnly=false;
    Adapter* extraCodec;
    unsigned extraId;
    void (*selectCodec)(unsigned)=nullptr;
#ifdef PIN_DUAL
    unsigned (*lane)(unsigned)=nullptr;
#endif
#ifdef ROUTE_DIAG
    void (*readRoute)(uint64_t*)=nullptr;
#endif
    Queue(const Cores& cpus,Adapter& x,Adapter& y,Batch& input,unsigned width,
          Adapter* extra=nullptr,unsigned id=0):
        topology(cpus),a(x),b(y),data(input),sync(width+1),extraCodec(extra),extraId(id){
        for(unsigned i=0;i<width;++i)pool.emplace_back([this,i]{work(i);});
        sync.arrive_and_wait();
    }
    ~Queue(){
        exit=true;sync.arrive_and_wait();
        for(auto& worker:pool)worker.join();
    }
    void work(unsigned id){
        Context first(a),second(b);
#ifdef READER_MODULES
        Context c2(*modules[0]),c3(*modules[1]);
#endif
        std::unique_ptr<Context> third;
        if(extraCodec)third=std::make_unique<Context>(*extraCodec);
        DWORD_PTR initial=0,prior=0;
        sync.arrive_and_wait();
        for(;;){
            sync.arrive_and_wait();
            if(exit)break;
            bool active=id<placement.size();
#ifdef PIN_DUAL
            unsigned selected=baselineId;
#endif
            if(active){
#ifdef CMD_ALL_ACTIVE
                if(selectCodec)selectCodec(codec);
#else
                if(selectCodec && codec)selectCodec(codec);
#endif
                auto cpu=placement[id];
                DWORD_PTR mask=cpu<64?DWORD_PTR(1)<<cpu:initial;
                if(mask!=prior){
                    auto was=SetThreadAffinityMask(GetCurrentThread(),mask);
                    check(was);if(!initial)initial=was;prior=mask;
                }
#ifdef PIN_DUAL
                if(encode && codec){
                    const bool e=codec==extraId && topology.efficiency[cpu]==0;
                    selected=lane(e);
                    check(selected==(e?187u:139u));
                }
#endif
            }
            sync.arrive_and_wait();
            sync.arrive_and_wait();
            if(active){
#ifdef READER_MODULES
#ifdef KERNEL_COMPARE
                Context& ctx=codec==1981?first:codec==1989?second:codec==2022?c2:c3;
#else
                Context& ctx=codec==1911?first:codec==1920?second:codec==1928?c2:c3;
#endif
#elif defined(PIN_DUAL)
                Context& ctx=encode && codec?second:first;
#elif defined(SCOUT_HYBRID)
                // Fixed worker affinity. Resolve the encoder once per
                // batch and share the control reader for every restore.
                const bool slowClass=topology.efficiency[placement[id]]==0;
                Context& ctx=!encode || !codec?first:slowClass?*third:
                             codec==extraId?first:second;
#elif defined(JOIN_COMPARE)
                Context& ctx=(codec&1)?second:first;
#else
                Context& ctx=third && codec==extraId?*third:codec?second:first;
#endif
                size_t j=id;
                for(;;){
                    size_t slot;
#ifdef GAP_DUAL
                    if(sparseWorkers){
                        // Dispatch the two disjoint slot ranges separately.
                        // Every lane can take general work. Only the leading
                        // lanes can stream the primarily verbatim frames.
                        if(preferSparse && id<sparseWorkers){
                            slot=sparseCursor.fetch_add(1,std::memory_order_relaxed);
                            if(slot>=data.count){
                                slot=cursor.fetch_add(1,std::memory_order_relaxed);
                                if(slot>=sparseStart)break;
                            }
                        }else{
                            slot=cursor.fetch_add(1,std::memory_order_relaxed);
                            if(slot>=sparseStart){
                                if(id>=sparseWorkers)break;
                                slot=sparseCursor.fetch_add(1,std::memory_order_relaxed);
                            }
                        }
                    }else
#endif
                    slot=cyclic?j:cursor.fetch_add(1,std::memory_order_relaxed);
                    if(slot>=data.count)break;
                    j+=placement.size();
#ifdef BALANCE_POOL
                    auto i=tail?(*tail)[slot]:data.order[slot];
#else
                    auto i=data.order[slot];
#endif
                    auto& r=data.ticks[i];
                    auto p=data.packed.data()+capacity*i;
                    auto n=data.len(i);
                    r.thread=id;r.first=GetCurrentProcessorNumber();
                    ULONG64 begin,end;
                    check(QueryThreadCycleTime(GetCurrentThread(),&begin));
                    r.start=Clock::now();
                    if(encode)r.bytes=ctx.pack(data.input.data()+i*block,n,p);
                    else check(ctx.a.decode(p,r.bytes,data.decoded.data()+i*block,n,&ctx.opt)==int64_t(n));
                    r.stop=Clock::now();
#ifdef ROUTE_DIAG
                    if(encode)readRoute(r.route);
#endif
                    check(QueryThreadCycleTime(GetCurrentThread(),&end));
                    r.cycles=end-begin;r.last=GetCurrentProcessorNumber();
#ifdef PIN_DUAL
                    r.used=selected;
#elif defined(SCOUT_HYBRID)
                    r.used=&ctx==&first?baselineId:&ctx==&second?CMD_PRIOR:extraId;
#endif
                }
            }
            sync.arrive_and_wait();
        }
    }
    static void header(){
        puts("layout,trial,mode,codec,op,frame,raw,packed,tag,worker,cpu,end_cpu,core,eff,start,stop,cycles,plan,wall,peak");
    }
    template<typename Plan>void run(const char* label,int t,unsigned mode,unsigned version,bool fixed,
                                    const std::vector<unsigned>& assignment,Plan plan,
                                    const std::vector<unsigned>* decoder=nullptr){
        codec=version;cyclic=fixed;
        for(auto compression:{true,false}){
            if(restoreOnly && compression)continue;
            encode=compression;
            placement=(!encode && decoder)?*decoder:assignment;
            check(!placement.empty() && placement.size()<=pool.size());
            if(!encode)std::fill(data.decoded.begin(),data.decoded.end(),char(0xcd));
            for(auto& r:data.ticks)r.cycles=0;
            constexpr bool timed=std::is_invocable_v<Plan,Batch&,bool,unsigned,std::vector<unsigned>&>;
            if constexpr(!timed){sync.arrive_and_wait();sync.arrive_and_wait();}
            auto start=Clock::now();
            cursor.store(0,std::memory_order_relaxed);
            if constexpr(timed){
                plan(data,encode,mode,placement);
                check(!placement.empty() && placement.size()<=pool.size());
                sync.arrive_and_wait();sync.arrive_and_wait();
            }else plan(data,encode,mode);
            auto planned=Clock::now();
            sync.arrive_and_wait();sync.arrive_and_wait();
            auto end=Clock::now();
            data.verify(encode);
            PROCESS_MEMORY_COUNTERS memory{};
            check(K32GetProcessMemoryInfo(GetCurrentProcess(),&memory,sizeof(memory)));
            for(size_t i=0;i<data.count;++i){
                auto& r=data.ticks[i];
                auto cpu=placement[r.thread];
                check(r.cycles && (cpu>=64 || (r.first==cpu && r.last==cpu)));
                printf("%s,%d,%u,%u,%c,%zu,%zu,%zu,%u,%u,%u,%u,%u,%u,%.6f,%.6f,%llu,%.6f,%.6f,%zu\n",
#ifdef SCOUT_HYBRID
                       label,t,mode,r.used,encode?'e':'d',i,data.len(i),r.bytes,
#else
                       label,t,mode,version>1?version:version?620:baselineId,encode?'e':'d',i,data.len(i),r.bytes,
#endif
#ifdef GAP_FILES
                         unsigned(Byte(data.packed[capacity*i+9+(Byte(data.packed[capacity*i])==243?(data.len(i)+131071)/131072:0)])),
                         r.thread,r.first,r.last,
#else
                         unsigned(Byte(data.packed[capacity*i])),r.thread,r.first,r.last,
#endif
                       topology.physical[r.first],topology.efficiency[r.first],
                       ms(r.start-start),ms(r.stop-start),r.cycles,ms(planned-start),ms(end-start),memory.PeakWorkingSetSize);
            }
        }
        std::fflush(stdout);
    }
};
static void fifo(Batch& b,bool,unsigned){std::iota(b.order.begin(),b.order.end(),0);}
