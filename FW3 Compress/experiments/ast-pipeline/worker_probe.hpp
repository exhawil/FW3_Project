#pragma once
#include "../ast-engine/probe.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
namespace astprobe {
#ifdef _WIN32
inline bool threadTime(U& ns) noexcept {
    FILETIME created,ended,kernel,user;
    if(!GetThreadTimes(GetCurrentThread(),&created,&ended,&kernel,&user))return false;
    auto ticks=[](FILETIME t){return (U(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    ns=(ticks(kernel)+ticks(user))*100;
    return true;
}
#endif
inline U cycles() noexcept {
#ifdef _WIN32
    ULONG64 n{};
    if(QueryThreadCycleTime(GetCurrentThread(),&n))return n;
#endif
    return 0;
}
inline void header() {
#ifdef _WIN32
    HANDLE h{};
    auto status=EnableThreadProfiling(GetCurrentThread(),THREAD_PROFILING_FLAG_DISPATCH,1,&h);
    PERFORMANCE_DATA data{};
    data.Size=sizeof(data);data.Version=PERFORMANCE_DATA_VERSION;
    if(!status) {
        status=ReadThreadProfilingData(h,READ_THREAD_PROFILING_FLAG_HARDWARE_COUNTERS,&data);
        DisableThreadProfiling(h);
    }
    std::fprintf(stderr,"# hardware_status=%lu counters=%u\n",status,unsigned(data.HwCountersCount));
#endif
    std::fputs("trial,phase,worker,metric,calls,bytes,ns,output\n",stderr);
}
struct Worker {
    Data data{};
    U base,initial;
    Data& result;
    Worker(U start,Data& dst):base(start),initial(cycles()),result(dst) {
        current=&data;
#ifdef _WIN32
        data.firstCpu=GetCurrentProcessorNumber();
        data.cpuSamples=threadTime(data.cpuNs);
#endif
        data.start=now()-base;
    }
    ~Worker(){
        data.end=now()-base;
        auto c=cycles();
        if(initial && c>initial)data.cycles=c-initial;
#ifdef _WIN32
        data.lastCpu=GetCurrentProcessorNumber();
        U finish{};
        if(data.cpuSamples && threadTime(finish) && finish>=data.cpuNs) {
            data.cpuNs=finish-data.cpuNs;
            ++data.cpuSamples;
        }
#endif
        result=data;
        current=nullptr;
    }
};
struct Job {
    U start=now(),id,size,base;
    Job(U id,U size,U base):id(id),size(size),base(base) {}
    ~Job() {
        auto& d=*current;
        ++d.jobs;
        d.longest=std::max(d.longest,now()-start);
        d.lastStart=start-base; d.id=id; d.lastSize=size;
    }
};
inline void dump(int trial,bool pack,const std::vector<Data>& workers) {
    static constexpr const char* labels[]={
        "build_sequences","entropy","literal_encode","sequence_headers","execute_sequences","literal_decode",
        "engine","check","configure","codec","digest","frame_tag","store_copy","outer_digest","input_copy","output_copy",
        "external","fallback","frame_scan",
        "r_store","r_match","r_fast_entropy","r_entropy","r_lz4","r_compact","r_balanced","r_fast_code","r_sparse",
        "d_store","d_match","d_zstd","d_lz4","lt4k","lt64k","lt512k","ge512k"};
    static_assert(std::size(labels)==total);
    for(unsigned i=0;i<workers.size();++i) {
        const auto& d=workers[i];
        auto emit=[&](const char* label,U n,U bytes,U ns,U out) {
            std::fprintf(stderr,"%d,%c,%u,%s,%llu,%llu,%llu,%llu\n",trial,pack?'C':'D',i,label,
                (unsigned long long)n,(unsigned long long)bytes,(unsigned long long)ns,(unsigned long long)out);
        };
        emit("worker",d.jobs,d.start,d.end-d.start,d.cycles);
        // Coarse OS accounting. Endpoint CPUs are samples, not a migration count.
        if(d.cpuSamples==2)emit("cpu",2,d.firstCpu,d.cpuNs,d.lastCpu);
        emit("last",d.id,d.lastSize,d.lastStart,d.longest);
        for(unsigned j=0;j<total;++j) {
            auto r=d.rows[j];
            if(r.calls)emit(labels[j],r.calls,r.bytes,r.ns,r.output);
        }
    }
}
}
