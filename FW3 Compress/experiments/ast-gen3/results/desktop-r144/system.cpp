#define wmain prior_main
#include "resident.cpp"
#include "encode.hpp"
#undef wmain
#include <psapi.h>
#include <set>
#pragma comment(lib,"psapi.lib")
// Generate the same two anonymous in-memory streams per binary. Nothing
// from the system files is sent back except sizes and whole-stream hashes.
int wmain(int argc,wchar_t** argv)try{
    need(argc==4);
    auto arm=std::stoul(argv[1]),pair=std::stoul(argv[2]),workers=std::stoul(argv[3]);
    Vec raw,packed;
    constexpr size_t plainSize=96u<<20,compressedSize=256u<<20;
    {
        wchar_t folder[MAX_PATH];auto n=GetSystemDirectoryW(folder,MAX_PATH);need(n && n<MAX_PATH);
        std::vector<fs::path> paths;
        for(auto& e:fs::directory_iterator(folder)){
            if(e.path().extension()!=L".dll" || !e.is_regular_file() || e.is_symlink())continue;
            if(e.file_size()>=65536 && e.file_size()<=(16u<<20))paths.push_back(e.path());
        }
        std::sort(paths.begin(),paths.end());
        std::set<uint64_t> seen;
        auto comp=libdeflate_alloc_compressor(1);need(comp!=nullptr);
        for(auto& path:paths){
            Vec data(fs::file_size(path));
            if(!std::ifstream(path,std::ios::binary).read((char*)data.data(),data.size()))continue;
            if(!seen.insert(hash(data)).second)continue;
            if(raw.size()<plainSize){
                raw.insert(raw.end(),data.begin(),data.end());
                continue;
            }
            size_t pos=packed.size();
            packed.resize(pos+libdeflate_deflate_compress_bound(comp,data.size()));
            auto z=libdeflate_deflate_compress(comp,data.data(),data.size(),packed.data()+pos,packed.size()-pos);
            need(z);packed.resize(pos+z);
            if(packed.size()>=compressedSize)break;
        }
        libdeflate_free_compressor(comp);
        need(raw.size()>=plainSize && packed.size()>=compressedSize);
        raw.resize(plainSize);packed.resize(compressedSize);
    }
    auto dll=fs::absolute("FW3Ast.dll");
    RouteApi api(dll.c_str(),true,workers>1),reader(dll.c_str(),false,workers>1);
    Pool<RouteBase> enc(workers,api),dec(workers,reader);
    auto ms=[](auto dt){return std::chrono::duration<double,std::milli>(dt).count();};
    for(unsigned blend:{0u,1u}){
        Vec x=packed;
        if(blend)x.insert(x.begin()+(112u<<20),raw.begin(),raw.end());
        uint64_t initial=hash(x);
        Vec archive(x.size()+x.size()/8+65536),y(x.size());
        for(unsigned k=0;k<5;++k){
            auto start=Clock::now();
            auto size=resident::compress(x,archive,enc);
            auto t=Clock::now();
            auto data=View(archive).first(size);
            std::fill(y.begin(),y.end(),B(0xcd));
            auto a=Clock::now();
            resident::restore(data,y,dec);
            auto end=Clock::now();
            need(x==y && initial==hash(x));
            PROCESS_MEMORY_COUNTERS counters{};
            need(GetProcessMemoryInfo(GetCurrentProcess(),&counters,sizeof(counters)));
            printf("%s,%u,%u,%u,%u,%zu,%.3f,%.3f,%llu,%zu,%llu,%zu\n",
                blend?"mixed":"deflate",unsigned(arm),unsigned(workers),unsigned(pair),k,size,
                ms(t-start),ms(end-a),hash(data),x.size(),initial,counters.PeakWorkingSetSize);
            fflush(stdout);
        }
    }
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
