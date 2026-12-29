// Compile alone. The child exits from a real partial write without unwinding.
#include <windows.h>
#include <shlobj.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs=std::filesystem;
static bool interrupt{};
static BOOL WINAPI testWrite(HANDLE h,const void* data,DWORD bytes,DWORD* written,OVERLAPPED* overlapped) {
    if(!interrupt) return WriteFile(h,data,bytes,written,overlapped);
    if(bytes>7 && WriteFile(h,data,7,written,overlapped) && *written==7) ExitProcess(73);
    ExitProcess(74);
}
#define WriteFile testWrite
#include "Fw3Data.hpp"
#undef WriteFile

namespace data=fw3::data;
using Record=std::array<unsigned char,96>;
static bool matches(const fs::path& path,const Record& record) {
    Record actual{};
    std::ifstream file(path,std::ios::binary);
    return file.read(reinterpret_cast<char*>(actual.data()),actual.size()) && actual==record && file.peek()==EOF;
}

int wmain(int argc,wchar_t** argv) {
    Record first{},next{};
    next.fill(0xaa);
    if(argc==2 && !std::wcscmp(argv[1],L"--interrupt")) {
        const auto path=fs::current_path()/L"data.bin";
        if(!matches(path,first)) return 2;
        interrupt=true;
        return data::write_file_atomic(path,next.data(),sizeof(next))?3:4;
    }
    GUID guid{};
    wchar_t name[39]{};
    if(FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid,name,39)) return 5;
    const auto dir=fs::temp_directory_path()/name;
    if(!fs::create_directory(dir)) return 6;
    struct Cleanup {
        fs::path dir;
        ~Cleanup(){std::error_code ec; fs::remove_all(dir,ec);}
    } cleanup{dir};
    const auto path=dir/L"data.bin";
    if(!data::write_file_atomic(path,first.data(),sizeof(first))) return 7;
    wchar_t exe[32768]{},args[]=L"AtomicData --interrupt";
    if(!GetModuleFileNameW(nullptr,exe,32768)) return 8;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if(!CreateProcessW(exe,args,nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,dir.c_str(),&si,&pi)) return 9;
    CloseHandle(pi.hThread);
    DWORD code{};
    const bool stopped=WaitForSingleObject(pi.hProcess,20000)==WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess,&code);
    CloseHandle(pi.hProcess);
    if(!stopped || code!=73 || !matches(path,first)) return 10;
    int left=0;
    for(const auto& entry:fs::directory_iterator(dir)) if(entry.path()!=path) ++left;
    const fs::path longName=L"\\\\?\\"+dir.native()+L"\\"+std::wstring(245,L'x')+L".bin";
    const bool longOk=data::write_file_atomic(longName,next.data(),sizeof(next)) && matches(longName,next);
    if(longOk) DeleteFileW(longName.c_str());
    std::printf("interrupted=%lu preserved=1 temporary=%d long=%d\n",code,left,longOk);
    for(bool shared:{false,true}) {
        std::array<double,101> elapsed{};
        Record previous=first;
        for(unsigned i=0;i<elapsed.size();++i) {
            const auto file=shared?CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_DELETE,
                nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr):INVALID_HANDLE_VALUE;
            if(shared && file==INVALID_HANDLE_VALUE) return 11;
            next.fill(static_cast<unsigned char>(i+1));
            const auto start=std::chrono::steady_clock::now();
            const bool ok=data::write_file_atomic(path,next.data(),sizeof(next));
            elapsed[i]=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
            if(shared) {
                Record old{};
                DWORD n{};
                const bool read=ReadFile(file,old.data(),sizeof(old),&n,nullptr) && n==sizeof(old);
                CloseHandle(file);
                if(!read || old!=previous) return 12;
            }
            if(!ok || !matches(path,next)) return 13;
            previous=next;
        }
        std::sort(elapsed.begin(),elapsed.end());
        std::printf("shared=%d us=%.1f/%.1f/%.1f\n",shared,elapsed[50],elapsed[95],elapsed[99]);
        if(!data::write_file_atomic(path,first.data(),sizeof(first))) return 14;
    }
    const auto key=L"FW3 Atomic Test "+std::wstring(name);
    const auto folder=data::directory(key.c_str());
    if(folder.empty() || !fs::create_directories(folder)) return 16;
    Cleanup settings{folder};
    if(!data::write(key.c_str(),L"sample",first.data(),sizeof(first))) return 17;
    const auto sample=folder/L"sample.bin";
    bool avoided=false;
    for(bool change:{false,true}) {
        std::array<double,101> elapsed{};
        IO_COUNTERS before{},after{};
        if(!GetProcessIoCounters(GetCurrentProcess(),&before)) return 18;
        for(unsigned i=0;i<elapsed.size();++i) {
            first[0]=change?static_cast<unsigned char>(i+1):0;
            const auto start=std::chrono::steady_clock::now();
            const bool ok=data::write(key.c_str(),L"sample",first.data(),sizeof(first));
            elapsed[i]=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count();
            if(!ok) return 19;
        }
        if(!GetProcessIoCounters(GetCurrentProcess(),&after) || !matches(sample,first)) return 20;
        std::sort(elapsed.begin(),elapsed.end());
        const auto writes=after.WriteTransferCount-before.WriteTransferCount;
        const auto reads=after.ReadTransferCount-before.ReadTransferCount;
        std::printf("changed=%d us=%.1f/%.1f/%.1f read=%llu write=%llu\n",change,elapsed[50],elapsed[95],elapsed[99],reads,writes);
        if(!change) avoided=writes==0;
        if(change && (reads || writes<elapsed.size()*sizeof(first))) return 21;
    }
    if(!data::write_file_atomic(sample,next.data(),sizeof(next)) ||
       !data::write(key.c_str(),L"sample",first.data(),sizeof(first)) || !matches(sample,first)) return 22;
    if(!fs::remove(sample) || !fs::remove(folder) ||
       !data::write(key.c_str(),L"sample",first.data(),sizeof(first)) || !matches(sample,first)) return 23;
    return left || !longOk || !avoided?15:0;
}
