#include "engine.hpp"
#include "samples.hpp"
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <psapi.h>
#endif
namespace g4 {
struct Record {
    std::u8string name;
    u64 length,mtime;
    bool operator==(const Record &) const=default;
};
using Catalog=std::vector<Record>;
Catalog collect(const fs::path &root,Bytes &tape) {
    Catalog c;
    u64 bytes=0;
    for(auto &e:fs::recursive_directory_iterator(root)) {
        require(!e.is_symlink());
        if(e.is_directory()) continue;
        require(e.is_regular_file());
        const auto name=e.path().lexically_relative(root).generic_u8string();
        const auto n=e.file_size();
        const auto m=e.last_write_time().time_since_epoch().count();
        require(n<=streamLimit-bytes && !name.empty() && name.size()<=65535);
        c.push_back({name,n,u64(m)});
        bytes+=n;
    }
    std::sort(c.begin(),c.end(),[](auto &a,auto &b){return a.name<b.name;});
    require(c.size()<=1000000);
    tape.reserve(size_t(std::min(streamLimit,bytes+64*c.size()+16)));
    tape.resize(size_t(bytes));
    size_t pos=0;
    for(const auto &r:c) {
        std::ifstream in(root/r.name,std::ios::binary);
        if(!in || (r.length && !in.read(reinterpret_cast<char*>(tape.data()+pos),r.length)) ||
           in.peek()!=std::char_traits<char>::eof()) throw std::runtime_error("input changed");
        pos+=r.length;
    }
    return c;
}
void appendCatalog(Bytes &tape,const Catalog &c) {
    const size_t origin=tape.size();
    auto put=[&](u64 x,u32 n) {
        const size_t p=tape.size();
        require(p+n<=streamLimit);tape.resize(p+n);little(tape,u32(p),x,n);
    };
    put(0x31433447,4);put(c.size(),4);
    for(auto &r:c) {
        put(r.length,8);put(r.mtime,8);put(r.name.size(),2);
        require(r.name.size()<=streamLimit-tape.size());
        tape.insert(tape.end(),r.name.begin(),r.name.end());
    }
    put(tape.size()-origin,8);
}
Catalog splitCatalog(View back) {
    require(back.size()>=16 && back.size()<=streamLimit);
    const auto n=loadLE(back,u32(back.size()-8),8);
    require(n>=8 && n<=back.size()-8);
    u64 left=back.size()-8-n;
    auto cat=back.subspan(size_t(left),size_t(n));
    auto get=[&](u32 k) {
        require(k<=cat.size());
        const u64 x=loadLE(cat,0,k);cat=cat.subspan(k);return x;
    };
    require(get(4)==0x31433447);
    const u32 count=u32(get(4));
    require(count<=1000000 && count<=cat.size()/19);
    Catalog records;records.reserve(count);
    for(u32 i=0;i<count;++i) {
        const u64 bytes=get(8),mtime=get(8);
        const size_t len=size_t(get(2));
        require(len && len<=cat.size() && bytes<=left);
        std::u8string name(len,u8' ');
        std::memcpy(name.data(),cat.data(),len);
        records.push_back({std::move(name),bytes,mtime});
        cat=cat.subspan(len);left-=bytes;
    }
    require(!left && cat.empty());return records;
}
void panel(Engine &engine,u32 group,bool save) {
    Bytes x;
    const auto cat=collect(base/"Baseline"/groups[group],x);
    const size_t payload=x.size();
    require(payload && !cat.empty());
    Report stats;
    const double t=now();
    appendCatalog(x,cat);
    const auto archive=engine.pack(x,stats,96);
    const double t1=now();
    const auto back=restore(archive,20);
    const auto records=splitCatalog(back);
    const double t2=now();
    require(records==cat && x==back);
    size_t offset=0;
    for(auto &r:records) {
        require(r.length<=payload-offset && !std::memcmp(x.data()+offset,back.data()+offset,r.length));
        offset+=r.length;
    }
    require(offset==payload);
    if(save) writeBytes("panel"+std::to_string(group)+".g4b",archive);
    std::printf("%s files=%zu src=%zu meta=%zu\n",groups[group].c_str(),cat.size(),payload,x.size()-payload);
    std::printf(" bytes=%zu crc=%08x source=%08x\n",archive.size(),crc32c(archive),crc32c(x));
    std::printf(" ms %.3f %.3f rate %.2f %.2f\n",t1-t,t2-t1,payload*.001/(t1-t),payload*.001/(t2-t1));
    std::printf(" time %.1f %.1f %.1f %.1f %.1f %.1f\n",stats.read,stats.cross,stats.cull,stats.find,stats.encode,stats.finalize);
    std::printf(" levels %u %u %u raw %u removed %llu\n",stats.tiers[0],stats.tiers[1],stats.tiers[2],stats.plain,stats.dictionary);
    std::printf(" phrases %llu steps %llu\n",stats.entries,stats.edits);
#if defined(G4_BEYOND)
#if defined(G4_AHEAD)
    std::printf(" early %u (saved counts late only)\n",stats.early);
#endif
    std::printf(" paired %u tracked %u saved %llu\n",stats.paired,stats.foreign,stats.shrink);
    std::printf(" compare %.1f %.1f %.1f\n",stats.query,stats.local,stats.foreignTime);
#endif
}
}
int main(int argc,char **argv) try {
    using namespace g4;
    std::setvbuf(stdout,nullptr,_IONBF,0);
    if(argc<2 || std::string(argv[1])!="bench") {
        std::puts("bundle bench [first=0] [count=4] [save=0]");
        return argc<2?0:1;
    }
    const double t=now();
    Engine engine(20);
    const u32 first=argc>2?u32(std::stoul(argv[2])):0,count=argc>3?u32(std::stoul(argv[3])):4;
    const bool save=argc>4 && std::string(argv[4])=="1";
    require(first<4 && count && count<=4-first);
    Report tmp;
    const auto warm=noise(frameBits,17).bytes();
    require(restore(engine.pack(warm,tmp),1)==warm);
    std::printf("workers=20 init=%.2f catalog=G4C1\n",now()-t);
    for(u32 i=first;i<first+count;++i) panel(engine,i,save);
    std::printf("gpuBytes=%zu peak=%zu\n",gpuUsage.live.load(),gpuUsage.peak.load());
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS p{};
    require(K32GetProcessMemoryInfo(GetCurrentProcess(),&p,sizeof(p))!=0);
    std::printf("peakWS=%zu peakCommit=%zu\n",p.PeakWorkingSetSize,p.PeakPagefileUsage);
#endif
    std::puts("PASS");
} catch(const std::exception &e) {std::fprintf(stderr,"FAILED %s\n",e.what());return 1;}
