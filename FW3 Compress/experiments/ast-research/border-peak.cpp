#include "adapter.hpp"
#include <chrono>
static void peak(Adapter& api,unsigned mode,unsigned workers,const fs::path& path){
    check(workers>=1 && workers<=20);
    constexpr size_t total=610000000,frames=(total+block-1)/block;
    Bytes data(total),out(total),packed(frames*capacity);
    size_t used=0;
    for(unsigned i=0;i<1000;++i){
        char name[32];std::snprintf(name,sizeof(name),"%04u.bin",i);
        std::ifstream f(path/name,std::ios::binary|std::ios::ate);
        size_t n=size_t(f.tellg());check(n<=total-used);
        f.seekg(0);check(bool(f.read(data.data()+used,n)));used+=n;
    }
    check(used==total);
    std::atomic<size_t> bytes{};
    std::vector<std::thread> pool;
    for(unsigned i=0;i<workers;++i)pool.emplace_back([&,i]{
        auto select=reinterpret_cast<void(*)(unsigned)>(GetProcAddress(api.lib,"setBorder"));
        if(mode!=659){check(select!=nullptr);select(mode==921?1:2);}
        Context ctx(api);
        for(size_t b=i;b<frames;b+=workers){
            const auto n=std::min(block,total-b*block);
            char* raw=data.data()+b*block;
            char* buf=packed.data()+b*capacity;
            auto size=ctx.pack(raw,n,buf);
            ctx.restore(buf,size,raw,out.data()+b*block,n);
            bytes+=size;
        }
    });
    for(auto& t:pool)t.join();
    check(out==data);
    PROCESS_MEMORY_COUNTERS info{};
    check(K32GetProcessMemoryInfo(GetCurrentProcess(),&info,sizeof(info)));
    std::printf("%u,%u,%zu,%zu,%zu\n",workers,mode,bytes.load(),info.PeakWorkingSetSize,info.PeakPagefileUsage);
}
int wmain(int argc,wchar_t** argv)try{
    check(argc==5);Adapter a(argv[2]);
    peak(a,unsigned(std::stoul(argv[3])),unsigned(std::stoul(argv[4])),fs::path(argv[1])/"02-medium");
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
