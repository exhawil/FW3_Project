// Standalone research container for one ordinary file, separate from .ast.
#include "duo_win.hpp"
#include "stream.hpp"
#include <filesystem>
#include <cstdio>
#include <system_error>
namespace fs=std::filesystem;
using namespace ast3;
#ifdef ROUTE_FILE
#define SPARSE_TRIAL
#include "route-run.hpp"
static_assert(ROUTE_FILE==4 || ROUTE_FILE==5 || ROUTE_FILE==6);
#endif
static void win(bool ok){
    if(!ok)throw std::system_error(int(GetLastError()),std::system_category());
}
struct File {
    HANDLE h;
    File(const fs::path& path,bool output,DWORD extra=0):h(CreateFileW(path.c_str(),
        output?GENERIC_WRITE|DELETE:GENERIC_READ,output?0:FILE_SHARE_READ,nullptr,
        output?CREATE_NEW:OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_SEQUENTIAL_SCAN|extra,nullptr)){
        win(h!=INVALID_HANDLE_VALUE);
    }
    File(const File&)=delete;
    ~File(){CloseHandle(h);}
};
struct Input:File{
    uint64_t remaining,position=0;
    bool direct;
    alignas(page) std::array<B,page*2> metadata;
    uint64_t cached=0,end=0;
    explicit Input(const fs::path& path,bool raw=false):File(path,false,FILE_FLAG_OVERLAPPED|(raw?FILE_FLAG_NO_BUFFERING:0)),direct(raw){
        LARGE_INTEGER size{};
        win(GetFileSizeEx(h,&size));need(size.QuadPart>=0);
        remaining=size.QuadPart;
    }
    uint64_t left()const{return remaining;}
    struct Request {
        OVERLAPPED op{};
        bool busy=false;
        DWORD minimum=0;
        Request()=default;
        Request(const Request&)=delete;
        ~Request(){if(op.hEvent)CloseHandle(op.hEvent);}
        void issue(HANDLE h,Out data,uint64_t offset,size_t required){
            need(!busy && required && required<=data.size() && data.size()<=MAXDWORD);
            auto event=op.hEvent;
            if(!event){event=CreateEventW(nullptr,TRUE,FALSE,nullptr);win(event!=nullptr);}
            op={};op.hEvent=event;
            op.Offset=DWORD(offset);op.OffsetHigh=DWORD(offset>>32);
            minimum=DWORD(required);
            if(!ReadFile(h,data.data(),DWORD(data.size()),nullptr,&op)){
                const auto error=GetLastError();
                if(error!=ERROR_IO_PENDING)throw std::system_error(int(error),std::system_category());
            }
            busy=true;
        }
        DWORD finish(HANDLE h){
            need(busy);
            DWORD n=0;
            auto ok=GetOverlappedResult(h,&op,&n,TRUE);
            busy=false;
            win(ok);need(n>=minimum);
            return n;
        }
        void drain(HANDLE h)noexcept{
            if(!busy)return;
            DWORD ignored=0;
            GetOverlappedResult(h,&op,&ignored,TRUE);
            busy=false;
        }
    };
    std::array<Request,8> pending;
    size_t range(Out x,uint64_t pos,size_t cap=SIZE_MAX)const{
        Request r;
        need(cap!=0);
        size_t size=x.size();
        while(!x.empty()){
            auto piece=x.first(std::min(x.size(),cap));
            r.issue(h,piece,pos,1);
            DWORD n=r.finish(h);
            need(n<=piece.size());
            if(direct)return n;
            pos+=n;x=x.subspan(n);
        }
        return size;
    }

    void read(Out x,bool boost=false){
        need(x.size()<=remaining && x.size()<=groupBytes);
        if(direct){
            need(x.size()<=page);
            if(position<cached || position+x.size()>end){
                auto start=position&~uint64_t(page-1);end=0;
                auto bytes=range(metadata,start);
                cached=start;end=start+bytes;
            }
            need(position+x.size()<=end);
            std::memcpy(x.data(),metadata.data()+size_t(position-cached),x.size());
            position+=x.size();remaining-=x.size();return;
        }
        striped(x,position,boost);
        remaining-=x.size();position+=x.size();
    }
    void striped(Out x,uint64_t start,bool boost)const{
        std::array<std::future<size_t>,7> tasks;
        auto lanes=x.size()<(16u<<20)?1u:boost && std::thread::hardware_concurrency()>=16?8u:4u;
        auto stride=((x.size()+lanes-1)/lanes+4095)&~size_t(4095);
        size_t cap=lanes==4?1u<<20:frame;
        size_t offset=0;
        for(unsigned i=0;i+1<lanes;++i){
            tasks[i]=std::async(std::launch::async,&Input::range,this,x.subspan(offset,stride),start+offset,cap);
            offset+=stride;
        }
        range(x.subspan(offset),start+offset,cap);
        for(auto& task:tasks)if(task.valid())task.get();
    }
    // Only range reads run concurrently with setup. The coordinator owns
    // position and remaining. Join before publication and before closing h.
    std::future<std::unique_ptr<B[]>> first;
    void prepare(){
        if(remaining<groupBytes || std::thread::hardware_concurrency()<8)return;
        need(!direct && !position && !first.valid());
        first=std::async(std::launch::async,[this]{
            auto buf=std::make_unique_for_overwrite<B[]>(groupBytes);
            striped({buf.get(),groupBytes},0,true);
            return buf;
        });
    }
    Out readGroup(std::unique_ptr<B[]>& raw,size_t n,bool boost){
        need(n==std::min<uint64_t>(remaining,groupBytes) && n && !direct);
        if(first.valid()){
            need(!position && n==groupBytes && !raw);
            raw=first.get();
            remaining-=n;position+=n;
        }else{
            if(!raw)raw=std::make_unique_for_overwrite<B[]>(n);
            read({raw.get(),n},boost);
        }
        return {raw.get(),n};
    }
    void packets(std::span<Out> spans,std::span<const size_t> sizes){
        size_t total=0;
        need(sizes.size()==spans.size() && spans.size()<=slots);
        for(size_t i=0;i<spans.size();++i){
            need(sizes[i] && sizes[i]<=remaining-total && sizes[i]<=spans[i].size());
            total+=sizes[i];
        }
        // Prepare views privately. Publish them and advance the logical
        // cursor only after all reads succeed, including partial EOF sectors.
        std::array<Out,slots> ready{};
        auto pos=position;
        try{
            for(size_t i=0;i<spans.size();++i){
                auto x=spans[i];auto n=sizes[i];
                if(direct){
                    auto& r=pending[i%pending.size()];
                    if(r.busy)r.finish(h);
                    size_t pad=pos&(page-1);
                    size_t shift=(-uintptr_t(x.data()))&(page-1);
                    auto len=(n+pad+page-1)&~(page-1);
                    need(shift+len<=x.size());
                    r.issue(h,x.subspan(shift,len),pos-pad,n+pad);
                    ready[i]=x.subspan(shift+pad,n);
                }else{
                    ready[i]=x.first(n);
                    range(ready[i],pos);
                }
                pos+=n;
            }
            for(auto& r:pending)if(r.busy)r.finish(h);
        }catch(...){
            for(auto& r:pending)r.drain(h);
            throw;
        }
        std::copy_n(ready.begin(),spans.size(),spans.begin());
        remaining-=total;position+=total;
    }
};
struct Output:File{
    static constexpr size_t block=4096,chunk=4u<<20;
    bool published=false,uncached;
    uint64_t bytes=0;
    std::unique_ptr<B[]> storage;
    B* staging=nullptr;
    size_t used=0;
    static bool local(const fs::path& path){
        wchar_t volume[MAX_PATH]{},name[32]{};
        DWORD cluster=0,sector=0,free=0,total=0;
        return GetVolumePathNameW(path.parent_path().c_str(),volume,MAX_PATH) &&
            GetDriveTypeW(volume)==DRIVE_FIXED &&
            GetVolumeInformationW(volume,nullptr,0,nullptr,nullptr,nullptr,name,32) &&
            !wcscmp(name,L"NTFS") &&
            GetDiskFreeSpaceW(volume,&cluster,&sector,&free,&total) && sector && !(block%sector);
    }
    Output(const fs::path& path,bool direct):File(path,true,direct?FILE_FLAG_NO_BUFFERING:0),uncached(direct){}
    void issue(View x){
        while(!x.empty()){
            DWORD n=0;
            win(WriteFile(h,x.data(),DWORD(x.size()),&n,nullptr));
            need(n && n<=x.size() && (!uncached || n%block==0));
            x=x.subspan(n);
        }
    }
    void write(View x){
        need(x.size()<=groupBytes);
        bytes+=x.size();
        if(!uncached){issue(x);return;}
        while(!x.empty()){
            if(!used && !(uintptr_t(x.data())%block) && x.size()>=block){
                size_t n=x.size()/block*block;
                issue(x.first(n));x=x.subspan(n);
                continue;
            }
            if(!staging){
                storage=std::make_unique_for_overwrite<B[]>(chunk+block);
                staging=storage.get()+((-uintptr_t(storage.get()))&(block-1));
            }
            size_t n=std::min(chunk-used,x.size());
            std::memcpy(staging+used,x.data(),n);
            x=x.subspan(n);used+=n;
            if(used==chunk){issue({staging,chunk});used=0;}
        }
    }
    bool alignDirect()const{return uncached;}
    void sendPacket(Out padded){
        static_assert(page==block);
        need(padded.size()>=page+header);
        auto x=padded.subspan(page);
        if(!uncached || x.size()<block || used>=block || uintptr_t(x.data())%block!=used){
            write(x);
            return;
        }
        // Only the fence owner may touch the bytes preceding a packet.
        auto head=padded.subspan(page-used);
        if(used)std::memcpy(head.data(),staging,used);
        size_t n=head.size()/block*block;
        issue(head.first(n));
        bytes+=n-used;
        used=0;
        write(head.subspan(n));
    }
    void commit(const fs::path& target){
        if(used){
            auto aligned=(used+block-1)&~(block-1);
            std::memset(staging+used,0,aligned-used);
            issue({staging,aligned});
            if(aligned!=used){
                FILE_END_OF_FILE_INFO eof{};
                eof.EndOfFile.QuadPart=bytes;
                win(SetFileInformationByHandle(h,FileEndOfFileInfo,&eof,sizeof(eof)));
            }
        }
        LARGE_INTEGER lengthOnDisk{};
        win(GetFileSizeEx(h,&lengthOnDisk));
        need(lengthOnDisk.QuadPart>=0 && uint64_t(lengthOnDisk.QuadPart)==bytes);
        win(FlushFileBuffers(h));
        auto length=target.native().size()*sizeof(wchar_t);
        need(length && length<=65534);
        std::vector<B> buffer(sizeof(FILE_RENAME_INFO)+length);
        auto op=new(buffer.data()) FILE_RENAME_INFO{};
        op->ReplaceIfExists=FALSE;op->FileNameLength=DWORD(length);
        std::memcpy(op->FileName,target.c_str(),length);
        win(SetFileInformationByHandle(h,FileRenameInfo,op,DWORD(buffer.size())));
        published=true;
    }
    ~Output(){
        if(!published){
            FILE_DISPOSITION_INFO discard{TRUE};
            SetFileInformationByHandle(h,FileDispositionInfo,&discard,sizeof(discard));
        }
    }
};
int wmain(int argc,wchar_t** argv)try{
    if(argc==2 && std::wstring_view(argv[1])==L"--help"){
        puts("AST Gen3 lab: ast3 pack <file> <new.ag3> | ast3 unpack <archive.ag3> <new-file>");
        return 0;
    }
    need(argc==4);
    const auto op=std::wstring_view(argv[1]);
    need(op==L"pack" || op==L"unpack");
    wchar_t folder[32768];
    auto n=GetEnvironmentVariableW(L"ProgramW6432",folder,32768);
    need(n && n<32768);
    auto installed=fs::path(folder)/L"FW3 Compress"/L"FW3Ast.dll";
    auto path=fs::absolute(argv[2]);
    Input src(path,op==L"unpack" && Output::local(path) && fs::file_size(path)>=frame);
    auto dest=fs::absolute(argv[3]);
    need(!fs::exists(dest) && !dest.filename().empty());
    if(op==L"pack")src.prepare();
#ifdef ROUTE_FILE
    RouteApi api(installed.c_str(),op==L"pack");
#else
    Api api(installed.c_str());
#endif
    auto tmp=dest;
    tmp+=L".part-"+std::to_wstring(GetCurrentProcessId());
    Output dst(tmp,src.left()>=frame && Output::local(tmp));
    auto count=std::clamp(std::thread::hardware_concurrency(),1u,32u);
    if(op==L"pack")count=unsigned(std::min<uint64_t>(count,1+src.left()/frame));
#ifdef ROUTE_FILE
    api.arm=ROUTE_FILE;
    api.parallel=count>1;
    Pool<RouteBase> pool(count,api);
#else
    Pool<DuoBase> pool(count,api);
#endif
    auto stats=op==L"pack"?pack(src,dst,pool):unpack(src,dst,pool);
    dst.commit(dest);
    printf("bytes=%llu unique=%zu cuts=%zu shared=%zu shared_bytes=%zu links=%zu omitted=%zu\n",
        (unsigned long long)dst.bytes,stats.jobs,stats.cuts,stats.reused,stats.saved,stats.links,stats.omitted);
    return 0;
}catch(const std::exception& e){fprintf(stderr,"ast3: %s\n",e.what());return 1;}
