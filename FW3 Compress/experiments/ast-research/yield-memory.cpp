// Separate process for each codec and worker count. The same 610 MB
// input plus one reusable compressed and decoded buffer per worker.
#include "adapter.hpp"
#include <barrier>
#include <numeric>
using SetFn=void(*)(unsigned);
static PROCESS_MEMORY_COUNTERS counters(){
    PROCESS_MEMORY_COUNTERS m{};
    check(K32GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof m));return m;
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==5);
    auto id=std::stoul(argv[3]),workers=std::stoul(argv[4]);
    check(workers==1 || workers==20);
    Bytes input(610000000);
    size_t at=0;
    for(unsigned i=0;i<1000;++i){
        char part[32];std::snprintf(part,sizeof(part),"%04u.bin",i);
#ifdef CLUSTER_TEST
        auto path=fs::path(argv[1])/"03-hard"/part;
#else
        auto path=fs::path(argv[1])/"02-medium"/part;
#endif
        size_t n=fs::file_size(path);
        std::ifstream f(path,std::ios::binary);
        check(n<=input.size()-at && f.read(input.data()+at,n));at+=n;
    }
    check(at==input.size());
    Bytes packed(workers*capacity),decoded(workers*block);
    std::vector<size_t> sizes((at+block-1)/block);
    // Touch the buffers before loading any codec.
    for(size_t i=0;i<packed.size();i+=4096)packed[i]=1;
    for(size_t i=0;i<decoded.size();i+=4096)decoded[i]=1;
    std::barrier sync(workers+1);
    std::vector<std::thread> pool;
    auto start=counters();
    Adapter a(argv[2]);
    for(unsigned w=0;w<workers;++w)pool.emplace_back([&,w]{
        Context ctx(a);
        if(id!=659){
            for(auto name:{"setDuo","setDuoKernel"}){
                auto fn=SetFn(GetProcAddress(a.lib,name));check(fn);fn(4);
            }
#ifdef LITERAL_TRIAL
            auto choose=SetFn(GetProcAddress(a.lib,"setLiteral"));check(choose);choose(LITERAL_TRIAL);
#endif
#ifdef CLUSTER_TEST
            auto cluster=SetFn(GetProcAddress(a.lib,"setCluster"));check(cluster);cluster(id-198100);
#endif
        }
        sync.arrive_and_wait();
        for(size_t i=w;i<sizes.size();i+=workers){
            size_t len=std::min(block,at-i*block);
            auto p=input.data()+i*block;
            auto buf=packed.data()+capacity*w;
            sizes[i]=ctx.pack(p,len,buf);
            ctx.restore(buf,sizes[i],p,decoded.data()+block*w,len);
        }
        sync.arrive_and_wait();sync.arrive_and_wait();
    });
    sync.arrive_and_wait();sync.arrive_and_wait();
    auto end=counters();
    sync.arrive_and_wait();
    for(auto& thread:pool)thread.join();
    printf("%lu,%lu,%zu,%zu,%zu,%zu,%zu,%zu,%zu,%zu\n",id,workers,sizes.size(),
           std::accumulate(sizes.begin(),sizes.end(),size_t(0)),start.WorkingSetSize,
           start.PeakWorkingSetSize,end.PeakWorkingSetSize,start.PagefileUsage,
           start.PeakPagefileUsage,end.PeakPagefileUsage);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
