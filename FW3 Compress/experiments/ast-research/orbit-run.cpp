#define NOMINMAX
#include "../../AST/Gen2/src/ast/core.hpp"
#include <cstdio>
#include <fstream>
#include <windows.h>
#include <psapi.h>
#include <string>
extern "C" __declspec(dllimport) size_t origin(Byte*,size_t,const Byte**,size_t*);
unsigned orbitMode;
#ifdef GAP_SURVEY
extern "C" void gapSet(const char*,bool);
#endif
static double ms(Clock::duration d){return std::chrono::duration<double,std::milli>(d).count();}
int wmain(int argc,wchar_t** argv)try{
    require(argc>=6);
    unsigned width=std::stoul(argv[2]);int rounds=std::stoi(argv[3]);
    std::vector<unsigned> modes;
    for(int i=5;i<argc;++i)modes.push_back(std::stoul(argv[i]));
    require(width==1 || width==20);
    if(width==1)require(SetProcessAffinityMask(GetCurrentProcess(),1)!=0);
    puts("set,trial,width,mode,raw,archive,enc,dec,peak");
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
#ifdef LEAD_SAME
        Vec expected;
        std::vector<io::Record> original;
        size_t boundary=0;
#endif
        for(int t=rounds?-1:0;t<std::max(1,rounds);++t)
        for(size_t j=0;j<modes.size();++j){
            orbitMode=modes[(j+std::max(0,t))%modes.size()];
#ifdef GAP_SURVEY
            require(width==1 && !rounds);
            gapSet(name,false);
#endif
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
#ifdef GAP_SURVEY
            gapSet(name,true);
#endif
#ifdef LEAD_SAME
            if(orbitMode){
                if(expected.empty()){
                    require(orbitMode==164);
                    expected.assign(src.begin(),src.end());
                    original=tree.index;boundary=tree.payload;
                }else if(width==1){
                    require(expected.size()==src.size() && !std::memcmp(src.data(),expected.data(),src.size()));
                }else{
                    require(expected.size()==src.size() && boundary==tree.payload && original.size()==tree.index.size());
                    require(!std::memcmp(expected.data(),src.data(),offsetof(Header,indexHash)));
                    size_t meta=boundary-sizeof(Header)-tree.table().size();
                    require(!std::memcmp(expected.data()+sizeof(Header),src.data()+sizeof(Header),meta));
                    size_t moved=0;
                    for(size_t i=0;i<original.size();++i){
                        auto& x=original[i];auto& y=tree.index[i];
                        require(x.stored==y.stored && x.original==y.original && x.digest==y.digest);
                        require(x.offset<=expected.size()-x.stored && y.offset<=src.size()-y.stored);
                        require(!std::memcmp(expected.data()+x.offset,src.data()+y.offset,x.stored));
                        moved+=x.offset!=y.offset;
                    }
                    std::fprintf(stderr,"%s,%d,%u,%zu,%zu\n",name,t,orbitMode,moved,original.size());
                }
            }
#endif
            PROCESS_MEMORY_COUNTERS pm{};
            require(K32GetProcessMemoryInfo(GetCurrentProcess(),&pm,sizeof(pm))!=0);
            printf("%s,%d,%u,%u,%zu,%llu,%.6f,%.6f,%zu\n",name,t,width,orbitMode,total,U(len),
                   ms(b-a),ms(end-c),pm.PeakWorkingSetSize);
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
