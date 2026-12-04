#pragma once
namespace rescue {
using Digest=parallel_zip::Digest;
struct Part {uint64_t size;Digest digest;};
static constexpr char magic[]="FW3XOR1";
static constexpr size_t block=1u<<20;
static void write_at(HANDLE file,uint64_t offset,const void* src,DWORD length) {
    LARGE_INTEGER seek;seek.QuadPart=offset;
    if(cancelled() || !SetFilePointerEx(file,seek,nullptr,FILE_BEGIN) || !write_output(file,src,length))fail("Recovery write failed");
}
static void mix(HANDLE dst,uint64_t base,const unsigned char* data,uint64_t length,bool first) {
    vector<unsigned char> buf(block);
    for(uint64_t pos=0;pos<length;) {
        DWORD n=static_cast<DWORD>(min<uint64_t>(block,length-pos));
        if(first)write_at(dst,base+pos,data+pos,n);
        else {
            parallel_zip::read_at(dst,base+pos,buf.data(),n);
            for(DWORD i=0;i<n;++i)buf[i]^=data[pos+i];
            write_at(dst,base+pos,buf.data(),n);
        }
        pos+=n;
    }
}
static fs::path sidecar(fs::path base){base+=L".fw3rec";return base;}
static void create(const fs::path& dest,const vector<pair<fs::path,fs::path>>& parts) {
    if(parts.empty() || parts.size()>100000)fail("Unsupported recovery set size");
    const uint32_t count=static_cast<uint32_t>(parts.size());
    uint64_t start=sizeof(magic)+4+sizeof(Part)*count;
    Handle file;TemporaryOutput tmp(dest,&file);
    write_at(file.h,0,magic,sizeof(magic));write_at(file.h,sizeof(magic),&count,4);
    uint64_t span=0;
    for(uint32_t i=0;i<count;++i) {
        Mapping m(parts[i].first);Part p{m.size,parallel_zip::sha256(m.file.h,m.size)};
        if(!i)span=p.size;
        if(p.size>span || (i+1<count && p.size!=span))fail("Invalid split lengths");
        write_at(file.h,sizeof(magic)+4+sizeof(p)*i,&p,sizeof(p));
        mix(file.h,start,m.data,m.size,i==0);
    }
    tmp.commit(dest,false,true);
}
static void repair(fs::path side) {
    side=fs::absolute(side);
    if(lower(side.extension().wstring())!=L".fw3rec")fail("Select a .fw3rec recovery file");
    fs::path base=side;base.replace_extension();
    if(lower(base.extension().wstring())!=L".zip" && lower(base.extension().wstring())!=L".7z")fail("Invalid recovery filename");
    Mapping parity(side);
    if(parity.size<sizeof(magic)+4 || memcmp(parity.data,magic,sizeof(magic)))fail("Invalid recovery file");
    uint32_t count=u32(parity.data+sizeof(magic));
    size_t start=sizeof(magic)+4+size_t(count)*sizeof(Part);
    if(!count || count>100000 || start>=parity.size)fail("Invalid recovery table");
    const uint64_t span=parity.size-start;
    vector<Part> parts(count);memcpy(parts.data(),parity.data+sizeof(magic)+4,count*sizeof(Part));
    volumes::Name set{base,true,false,3};
    set_phase(OperationPhase::processing);
    int bad=-1;
    for(unsigned i=0;i<count;++i) {
        const auto& p=parts[i];if(!p.size || p.size>span || (i+1<count && p.size!=span))fail("Invalid recovery length");
        auto path=volumes::part(set,i+1);
        DWORD attr=GetFileAttributesW(path.c_str());
        if(attr!=INVALID_FILE_ATTRIBUTES && attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))fail("Unsafe recovery target");
        bool ok=false;
        if(fs::exists(path) && fs::file_size(path)==p.size){Mapping m(path);ok=parallel_zip::sha256(m.file.h,m.size)==p.digest;}
        if(!ok){if(bad>=0)fail("More than one volume needs recovery");bad=i;}
    }
    if(bad<0){wcout<<L"All volumes verified.\n";return;}
    auto path=volumes::part(set,bad+1);
    bool exists=fs::exists(path);
    if(exists && !choose_overwrite(path.wstring(),true))return;
    Handle file;TemporaryOutput tmp(path,&file);
    uint64_t size=parts[bad].size;mix(file.h,0,parity.data+start,size,true);
    for(unsigned i=0;i<count;++i)if(int(i)!=bad){Mapping m(volumes::part(set,i+1));mix(file.h,0,m.data,min<uint64_t>(m.size,size),false);}
    if(parallel_zip::sha256(file.h,size)!=parts[bad].digest)fail("Recovery checksum mismatch");
    if(cancelled())fail("Cancelled");
    set_phase(OperationPhase::finalizing);
    tmp.commit(path,exists);results.emplace_back(path,false);wcout<<L"Recovered: "<<path.wstring()<<L"\n";
}
}
