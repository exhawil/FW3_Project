#define NOMINMAX
#include "../../AST/Gen2/src/ast/core.hpp"
#include <cstdio>
#include <fstream>
#include <array>
#include <mutex>
#include <windows.h>
extern "C" __declspec(dllimport) size_t origin(Byte*,size_t,const Byte**,size_t*);
#ifdef ORBIT_TRACE
using Row=std::array<unsigned long long,25>;
static std::vector<Row> trace;
static std::mutex gate;
extern "C" void logOrbit(const unsigned long long* v){
    std::lock_guard lock(gate);
    std::copy_n(v,25,trace.emplace_back().begin());
}
#endif
int wmain(int argc,wchar_t** argv)try{
    require(argc==2 && SetProcessAffinityMask(GetCurrentProcess(),1));
    puts("set,route,hash,chain,key,window,start,low,raw,matched,seq,ns,zero,one,two,rep,short,long,directZero,same,second,third,near,far,shift,other");
    for(auto name:{"01-easy","02-medium","03-hard","04-random"}){
        std::vector<Vec> files(1000);Tree t;
        size_t total=0;
        for(unsigned i=0;i<1000;++i){
            char part[24];std::snprintf(part,sizeof(part),"%04u.bin",i);
            std::ifstream f(fs::path(argv[1])/name/part,std::ios::binary|std::ios::ate);
            require(bool(f));auto n=size_t(f.tellg());f.seekg(0);
            files[i].resize(n);total+=n;
            require(bool(f.read(reinterpret_cast<char*>(files[i].data()),n)));
            t.entries.push_back({std::to_string(i),n,io::Modified(std::chrono::seconds(1)),false});
        }
        require(total==610000000);
        Vec bytes(total+(2u<<20));io::MemoryOutput dst{bytes};

        trace.clear();
        auto len=t.encode(dst,1,[&](size_t i){return io::View(files.at(i));},nullptr);
        require(len<=bytes.size());io::View src=io::View(bytes).first(len);
        {
            Vec ref(bytes.size());
            const Byte* ptr[1000];size_t sizes[1000];
            for(size_t i=0;i<1000;++i){ptr[i]=files[i].data();sizes[i]=files[i].size();}
            require(origin(ref.data(),ref.size(),ptr,sizes)==len && !std::memcmp(bytes.data(),ref.data(),len));
        }

        Tree tree;io::MemoryInput input{src};tree.read(input,1);
        std::vector<size_t> cursor(files.size());std::vector<Byte> done(files.size());
        io::restore(input,tree.payload,tree.index,limits,1,nullptr,
            []{return std::make_unique<TreeDecoder>();},nullptr,tree.large,nullptr,tree.ends,
            [&](size_t i,U pos,io::View data,bool last){
                auto id=tree.files.at(i);auto& file=files.at(id);
                require(!done[id] && pos==cursor[id] && pos<=file.size() && data.size()<=file.size()-pos);
                require(data.empty() || !std::memcmp(data.data(),file.data()+pos,data.size()));
                cursor[id]+=data.size();done[id]=last;
                require(last==(cursor[id]==file.size()));
            },true);
        for(auto d:done)require(d);

        for(auto& row:trace){
            printf("%s",name);
            for(auto x:row)printf(",%llu",x);
            puts("");
        }
        std::fflush(stdout);
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
