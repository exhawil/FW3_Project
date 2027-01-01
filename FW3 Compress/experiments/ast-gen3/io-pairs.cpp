// Windows file-path comparison for the lab. Exit on the first mismatch.
#include <windows.h>
#include <psapi.h>
#include <filesystem>
#include <fstream>
#include <vector>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <algorithm>
#include <stdexcept>
namespace fs=std::filesystem;
using Clock=std::chrono::steady_clock;
using Bytes=std::vector<char>;
static void check(bool ok,const char* reason){
    if(!ok)throw std::runtime_error(reason);
}
static std::wstring quote(const fs::path& p){return L"\""+p.native()+L"\"";}
struct Run{double ms;size_t peak;double cpu;uint64_t read;};
static Run run(const fs::path& exe,bool encode,const fs::path& src,const fs::path& dst,
               const std::wstring& pack=L"pack"){
    auto cmd=quote(exe)+(encode?L" "+pack+L" ":L" unpack ")+quote(src)+L" "+quote(dst);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    auto start=Clock::now();
    check(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
        nullptr,nullptr,&si,&pi)!=0,"launch");
    CloseHandle(pi.hThread);
    DWORD status=0,code=1;
    size_t peak=0;
    while((status=WaitForSingleObject(pi.hProcess,2))==WAIT_TIMEOUT){
        PROCESS_MEMORY_COUNTERS mem{};
        if(GetProcessMemoryInfo(pi.hProcess,&mem,sizeof(mem)))peak=std::max(peak,mem.PeakWorkingSetSize);
    }
    double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    auto ok=GetExitCodeProcess(pi.hProcess,&code);
    FILETIME startTime{},endTime{},kernel{},user{};
    IO_COUNTERS io{};
    ok=ok && GetProcessTimes(pi.hProcess,&startTime,&endTime,&kernel,&user)
        && GetProcessIoCounters(pi.hProcess,&io);
    CloseHandle(pi.hProcess);
    check(status==WAIT_OBJECT_0 && ok && !code && peak,encode?"pack":"unpack");
    auto ticks=[](FILETIME t){return (uint64_t(t.dwHighDateTime)<<32)|t.dwLowDateTime;};
    return {ms,peak,(ticks(kernel)+ticks(user))/10000.,io.ReadTransferCount};
}
static void transfer(const fs::path& input,std::ostream& out,Bytes& buffer){
    std::ifstream in(input,std::ios::binary);
    check(bool(in),"source open");
    while(in.read(buffer.data(),buffer.size()) || in.gcount())
        out.write(buffer.data(),in.gcount());
    check(in.eof() && !in.bad() && out.good(),"source read");
}
static void compare(const fs::path& a,const fs::path& b,Bytes& x,Bytes& y){
    auto left=fs::file_size(a);
    check(left==fs::file_size(b),"length");
    std::ifstream f(a,std::ios::binary),g(b,std::ios::binary);
    while(left){
        auto n=std::min<size_t>(left,x.size());
        check(f.read(x.data(),n) && g.read(y.data(),n) && !std::memcmp(x.data(),y.data(),n),"bytes");
        left-=n;
    }
}
int wmain(int argc,wchar_t** argv)try{
    const bool split=argc==6 && std::wstring_view(argv[5])==L"--per-arm";
    check(argc==5 || split,"io-pairs control candidate panel new-folder [--per-arm]");
    const fs::path exe[]={fs::absolute(argv[1]),fs::absolute(argv[2])};
    const fs::path panel=argv[3],work=fs::absolute(argv[4]);
    check(fs::create_directory(work),"new scratch directory");
    auto source=work/L"input.bin",orig=work/L"control.ag3",temp=work/L"actual.ag3",out=work/L"out.bin";
    auto candidate=work/L"candidate.ag3";
    Bytes x(4<<20),y(x.size());
    std::ofstream file(source,std::ios::binary);
    for(int i=0;i<1000;++i){
        wchar_t name[24];swprintf_s(name,L"%04d.bin",i);
        transfer(panel/name,file,x);
    }
    file.close();
    check(file.good() && fs::file_size(source)==610000000,"panel size");
    puts("trial,arm,bytes,pack_ms,unpack_ms,pack_peak,unpack_peak");
    for(int t=-1;t<4;++t)for(int k=0;k<2;++k){
        int arm=k^(std::max(t,0)&1);
        auto& reference=split && arm?candidate:orig;
        auto& wire=t==-1 && (!arm || split)?reference:temp;
        auto a=run(exe[arm],true,source,wire);
        auto b=run(exe[arm],false,wire,out);
        compare(source,out,x,y);
        if(wire!=reference)compare(reference,wire,x,y);
        printf("%d,%d,%llu,%.4f,%.4f,%zu,%zu\n",t,arm,(unsigned long long)fs::file_size(wire),
               a.ms,b.ms,a.peak,b.peak);
        fflush(stdout);
        check(fs::remove(out) && (wire==reference || fs::remove(temp)),"output cleanup");
    }
    check((!split || fs::remove(candidate)) && fs::remove(orig) && fs::remove(source) && fs::remove(work),"scratch cleanup");
    return 0;
}catch(const std::exception& e){fprintf(stderr,"%s\n",e.what());return 1;}
