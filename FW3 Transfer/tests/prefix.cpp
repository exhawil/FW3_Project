#include <winsock2.h>
#include <bcrypt.h>
#include <atomic>
#include <thread>
#include <chrono>
static unsigned slow,reads,broken;
static HANDLE timer;
static std::atomic<unsigned> hashed;
static unsigned badHash;
static NTSTATUS WINAPI measured_hash(BCRYPT_HASH_HANDLE h,PUCHAR data,ULONG n,ULONG flags){
    if(++hashed==badHash)return -1;
    return BCryptHashData(h,data,n,flags);
}
static BOOL WINAPI measured_read(HANDLE file,LPVOID data,DWORD n,LPDWORD read,LPOVERLAPPED ov){
    if(++reads==broken){SetLastError(ERROR_READ_FAULT);return FALSE;}
    if(slow){
        LARGE_INTEGER due{};
        due.QuadPart=-std::max(1LL,static_cast<long long>(n)*slow*10/(1024*1024));
        if(!SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)||WaitForSingleObject(timer,1000)!=WAIT_OBJECT_0)std::abort();
    }
    return ReadFile(file,data,n,read,ov);
}
#define FW3_TRANSFER_APP_VERSION "test"
#define BCryptHashData measured_hash
#define ReadFile measured_read
#include "transfer.cpp"
#undef ReadFile
#undef BCryptHashData
#include "loopback.hpp"
namespace fw3::transfer {
void test(){
    File wait(CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS));
    timer=wait.value;
    check(timer);
    const auto path=fs::temp_directory_path()/(L"fw3-hash-"+std::to_wstring(GetCurrentProcessId()));
    File file(CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
    check(file.value!=INVALID_HANDLE_VALUE);
    std::vector<char> buffer(blockSize);
    Sha256 expected;
    constexpr size_t size=96*blockSize+313;
    for(size_t pos=0;pos<size;){
        const auto n=std::min(blockSize,size-pos);
        for(size_t i=0;i<n;++i)buffer[i]=char(i*11+pos/blockSize);
        write_file(file,Data(buffer).first(n));
        expected.add(Data(buffer).first(n));
        pos+=n;
    }
    auto digest=expected.digest();
    std::stop_source source;
    for(unsigned us:{0u,700u}){
        slow=us;
        std::vector<double> elapsed[2];
        for(int round=0;round<12;++round){
            const int pipeline=(round%4==1||round%4==2);
            check(SetFilePointerEx(file,{},nullptr,FILE_BEGIN));
            reads=0;
            auto start=Clock::now();
            auto actual=[&]{
                if(pipeline)return prefix_hash(file,size,buffer,source.get_token());
                Sha256 hash;
                for(auto left=size;left;){
                    check_stop(source.get_token());
                    auto n=read_file(file,Bytes(buffer).first(std::min(left,buffer.size())));
                    check(n>0);
                    hash.add(Data(buffer).first(n));
                    left-=n;
                }
                return hash.digest();
            }();
            auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            if(round>=2)elapsed[pipeline].push_back(ms);
            LARGE_INTEGER pos{};
            check(SetFilePointerEx(file,{},&pos,FILE_CURRENT)&&pos.QuadPart==size&&actual==digest&&reads==97);
        }
        for(auto& v:elapsed)std::ranges::sort(v);
        std::printf("96MiB+313 delay=%u us/MiB median serial %.2f overlap %.2f ms reads=%u\n",us,elapsed[0][2],elapsed[1][2],reads);
    }
    slow=0;
    for(unsigned fault:{0u,3u,71u}){
        reads=0;broken=fault;
        check(SetFilePointerEx(file,{},nullptr,FILE_BEGIN));
        bool failed=false;
        try{prefix_hash(file,size+1,buffer,source.get_token());}catch(const Error& e){
            failed=true;
            if(fault)check(e.message.find(L"(30)")!=std::wstring::npos);
        }
        check(failed&&(!fault||reads==fault));
    }
    broken=0;
    for(unsigned fault:{1u,2u,97u}){
        hashed=0;badHash=fault;
        check(SetFilePointerEx(file,{},nullptr,FILE_BEGIN));
        bool failed=false;
        try{prefix_hash(file,size,buffer,source.get_token());}catch(const Error& e){
            failed=e.message.find(L"SHA-256")!=std::wstring::npos;
        }
        check(failed&&hashed==fault);
    }
    badHash=0;
    for(size_t bytes:{size_t(0),size_t(1),blockSize*8-1,blockSize*8,blockSize*8+1}){
        check(SetFilePointerEx(file,{},nullptr,FILE_BEGIN));
        auto a=prefix_hash(file,bytes,buffer,source.get_token());
        check(SetFilePointerEx(file,{},nullptr,FILE_BEGIN));
        check(a==prefix_hash(file,bytes,Bytes(buffer).first(128*1024),{}));
    }
    std::puts("PASS length, threshold, truncation, disk error, first/second/last hash fault");
    HANDLE input{},output{};
    check(CreatePipe(&input,&output,nullptr,0));
    File in(input),out(output);
    std::atomic<bool> cancelled{};
    std::jthread reader([&]{
        try{prefix_hash(in,size,buffer,source.get_token());}
        catch(const Error& e){cancelled=e.message.find(L"취소")!=std::wstring::npos;}
    });
    Sleep(60);
    auto start=Clock::now();
    source.request_stop();
    auto status=WaitForSingleObject(reader.native_handle(),350);
    out.close();
    reader.join();
    std::printf("cancel blocked ReadFile %.2f ms cancelled=%d\n",std::chrono::duration<double,std::milli>(Clock::now()-start).count(),int(cancelled.load()));
    check(status==WAIT_OBJECT_0&&cancelled);
}
}
int main(){fw3::transfer::test();}
