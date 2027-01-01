#define NOMINMAX
#include <windows.h>
#include <filesystem>
#include <vector>
#include <chrono>
#include <cstdio>
#include <stdexcept>
#include <algorithm>
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
static double elapsed(Clock::time_point start){
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}
static void require(bool ok){if(!ok)throw std::runtime_error("unexpected benchmark state");}
struct File{
    HANDLE h;
    explicit File(const fs::path& p):h(CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,
        OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr)){
        require(h!=INVALID_HANDLE_VALUE);
    }
    ~File(){CloseHandle(h);}
    void consume(std::vector<char>& buf,size_t left){
        while(left){
            auto want=DWORD(std::min(left,buf.size()));
            DWORD got=0;
            require(ReadFile(h,buf.data(),want,&got,nullptr) && got==want);
            left-=got;
        }
    }
};
int wmain(int argc,wchar_t** v)try{
    require(argc==5);
    auto quote=[](const std::wstring& s){require(s.find(L'"')==s.npos);return L"\""+s+L"\"";};
    std::wstring cmd=quote(v[1])+L" extract "+quote(v[2])+L" --output "+quote(v[3])+L" --threads 20 --on-conflict fail";
    require(!fs::exists(v[3]));
    auto root=fs::path(v[3])/v[4],first=root/L"0000.bin";
    std::vector<char> buf(1<<20,1);
    constexpr size_t bytes=200000000;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    auto start=Clock::now();
    require(CreateProcessW(v[1],cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,nullptr,&si,&pi));
    CloseHandle(pi.hThread);
    require(WaitForSingleObject(pi.hProcess,INFINITE)==WAIT_OBJECT_0);
    auto done=Clock::now();
    DWORD code=1;
    require(GetExitCodeProcess(pi.hProcess,&code) && !code);
    CloseHandle(pi.hProcess);
    double firstBlock,one,sixteen,head;
    {
        File f(first);
        f.consume(buf,4096);firstBlock=elapsed(done);
        f.consume(buf,(1<<20)-4096);one=elapsed(done);
        f.consume(buf,15<<20);sixteen=elapsed(done);
        f.consume(buf,bytes-(16<<20));
        head=elapsed(done);
    }
    require(fs::file_size(first)==bytes);
    size_t total=bytes,count=1;
    double open=0,read=0,close=0;
    for(auto& e:fs::recursive_directory_iterator(root)){
        require(!e.is_symlink());
        if(!e.is_regular_file() || e.path()==first)continue;
        auto n=e.file_size();
        auto t=Clock::now();
        {
            File f(e.path());open+=elapsed(t);
            t=Clock::now();
            f.consume(buf,n);read+=elapsed(t);
            t=Clock::now();
        }
        close+=elapsed(t);
        total+=n;++count;
    }
    auto all=elapsed(done);
    require(total==610000000 && count==1000);
    auto again=Clock::now();
    File(first).consume(buf,bytes);
    auto warm=elapsed(again);

    double reopen=0;
    unsigned num=0;
    for(auto& e:fs::recursive_directory_iterator(root)){
        if(!e.is_regular_file() || !e.file_size() || e.file_size()>131072 || e.is_symlink())continue;
        auto t=Clock::now();
        File f(e.path());
        reopen+=elapsed(t);
        f.consume(buf,1);
        if(++num==32)break;
    }
    require(num==32);
    std::printf("%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f,%.6f\n",
        std::chrono::duration<double,std::milli>(done-start).count(),firstBlock,one,sixteen,head,all,warm,open,read,close,reopen);
    return 0;
}catch(...){std::fprintf(stderr,"restore/read probe failed (%lu)\n",GetLastError());return 1;}
