#define NOMINMAX
#include "../../AST/Gen2/src/ast/core.hpp"
#include <cstdio>
#include <fstream>
#include <windows.h>
#include <psapi.h>
#include <string>
extern "C" __declspec(dllimport) size_t origin(Byte*,size_t,const Byte**,size_t*);
unsigned orbitMode;
#include <array>
#include <mutex>
using Row=std::array<uint64_t,121>;
static Row totals[2];
static std::mutex lockStats;
extern "C" void leadBlock(unsigned bits,const uint64_t* data,size_t n){
    std::lock_guard lock(lockStats);
    auto& out=totals[bits==17];
    require(n==out.size());
    for(size_t j=0;j<n;++j)out[j]+=data[j];
}
static double ms(Clock::duration d){return std::chrono::duration<double,std::milli>(d).count();}
int wmain(int argc,wchar_t** argv)try{
    require(argc>=6);
    unsigned width=std::stoul(argv[2]);int rounds=std::stoi(argv[3]);
    std::vector<unsigned> modes;
    for(int i=5;i<argc;++i)modes.push_back(std::stoul(argv[i]));
    require(width==1 || width==20);
    if(width==1)require(SetProcessAffinityMask(GetCurrentProcess(),1)!=0);
    puts("set,bits,archive,probes,found,anchor,hot,pairs,wide,viable,continuation,kind,id,attempt,right,pairRight");
    std::wstring mask=argv[4];
    for(auto name:{"01-easy","02-medium","03-hard","04-random","05-extra"}){
        if(mask.find(name[1])==mask.npos)continue;
        std::vector<fs::path> paths;
        if(name[1]=='5'){
            std::ifstream manifest(argv[1]);
            std::string line;
            while(std::getline(manifest,line))paths.emplace_back(std::u8string((const char8_t*)line.data(),line.size()));
            require(!paths.empty());
        }else for(unsigned i=0;i<1000;++i){
            char part[24];std::snprintf(part,sizeof(part),"%04u.bin",i);
            paths.push_back(fs::path(argv[1])/name/part);
        }
        std::vector<Vec> files(paths.size()),restored(paths.size());size_t total=0;
        for(size_t i=0;i<paths.size();++i){
            std::ifstream f(paths[i],std::ios::binary|std::ios::ate);require(bool(f));
            auto n=size_t(f.tellg());f.seekg(0);files[i].resize(n);restored[i].resize(n);total+=n;
            require(bool(f.read(reinterpret_cast<char*>(files[i].data()),n)));
        }
        require(total && (name[1]=='5' || total==610000000));
        Vec bytes(total+(2u<<20));
        for(int t=rounds?-1:0;t<std::max(1,rounds);++t)
        for(size_t j=0;j<modes.size();++j){
            orbitMode=modes[(j+std::max(0,t))%modes.size()];
            Tree treeIn;
            for(size_t i=0;i<files.size();++i)treeIn.entries.push_back({std::to_string(i),files[i].size(),io::Modified(std::chrono::seconds(1)),false});
            io::MemoryOutput dst{bytes};
            const auto a=Clock::now();
            auto len=treeIn.encode(dst,width,[&](size_t i){return io::View(files.at(i));},nullptr);
            const auto b=Clock::now();
            require(len<=bytes.size());io::View src=io::View(bytes).first(len);
            std::vector<size_t> cursor(files.size());std::vector<Byte> done(files.size());
            const auto c=Clock::now();
            Tree tree;io::MemoryInput input{src};tree.read(input,width);
            io::restore(input,tree.payload,tree.index,limits,width,nullptr,
                []{return std::make_unique<TreeDecoder>();},nullptr,tree.large,nullptr,tree.ends,
                [&](size_t i,U pos,io::View data,bool last){
                    auto id=tree.files.at(i);auto& file=restored.at(id);
                    require(!done[id] && pos==cursor[id] && pos<=file.size() && data.size()<=file.size()-pos);
                    if(!data.empty())std::memcpy(file.data()+pos,data.data(),data.size());
                    cursor[id]+=data.size();done[id]=last;require(last==(cursor[id]==file.size()));
                },true);
            const auto end=Clock::now();
            for(auto d:done)require(d);
            require(restored==files);
            for(unsigned j=0;j<2;++j){
                auto& r=totals[j];
                for(unsigned i=0;i<81;++i){
                    printf("%s,%u,%llu",name,15+j*2,U(len));
                    for(unsigned col=0;col<8;++col)printf(",%llu",r[col]);
                    if(i<16)printf(",0,%u,%llu,%llu,%llu\n",i,r[8+i],r[24+i],r[40+i]);
                    else printf(",1,%u,%llu,0,0\n",i-16,r[56+i-16]);
                }
                r={};
            }
            std::fflush(stdout);
            if(!rounds && !orbitMode && width==1 && name[1]!='5'){
                Vec ref(bytes.size());
                const Byte* ptr[1000];size_t sizes[1000];
                for(size_t i=0;i<1000;++i){ptr[i]=files[i].data();sizes[i]=files[i].size();}
                require(origin(ref.data(),ref.size(),ptr,sizes)==len && !std::memcmp(bytes.data(),ref.data(),len));
            }
        }
    }
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
