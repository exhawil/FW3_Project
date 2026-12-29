// Isolated real Schannel transfer, with controlled slow reads only in this binary.
#include <winsock2.h>
#include <atomic>
#include <thread>
#include <chrono>
static std::atomic<unsigned> calls,background;
static DWORD sender;
static unsigned delayMs,failAt;
static HANDLE timer,stall,waiting;
static BOOL WINAPI measured_read(HANDLE file,LPVOID p,DWORD n,LPDWORD done,LPOVERLAPPED ov){
    const auto seq=++calls;
    if(GetCurrentThreadId()!=sender)++background;
    if(delayMs){
        LARGE_INTEGER due{};due.QuadPart=-10000LL*delayMs;
        if(!SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)||WaitForSingleObject(timer,1000)!=WAIT_OBJECT_0)std::abort();
    }
    if(failAt==seq){SetLastError(ERROR_READ_FAULT);return FALSE;}
    if(stall&&seq==3){SetEvent(waiting);return ReadFile(stall,p,n,done,ov);}
    return ReadFile(file,p,n,done,ov);
}
#define FW3_TRANSFER_APP_VERSION "test"
#define ReadFile measured_read
#include "transfer.cpp"
#undef ReadFile
#include "loopback.hpp"

namespace fw3::transfer {
struct Trial { double ms; unsigned reads,async; };
Trial exercise(bool pipeline,unsigned delay,unsigned rate=0,unsigned fault=0){
    Pair pair;
    configure_transfer(pair.client);
    configure_transfer(pair.server);
    const size_t total=(rate?2:24)*blockSize+719;
    const auto path=fs::temp_directory_path()/(L"fw3-send-"+std::to_wstring(GetCurrentProcessId()));
    File file(CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_FLAG_SEQUENTIAL_SCAN|FILE_FLAG_DELETE_ON_CLOSE,nullptr));
    check(file.value!=INVALID_HANDLE_VALUE);
    std::vector<char> data(total),got(total);
    for(size_t i=0;i<total;++i)data[i]=char(i*19+i/blockSize);
    write_file(file,data);
    check(SetFilePointerEx(file,{},nullptr,FILE_BEGIN));
    std::jthread sink([&]{
        Stream in(pair.server,{});
        in.protect(true,{},false);
        in.write_number(0);
        in.read(Bytes(got).first(fault?(fault-1)*blockSize:total));
    });
    Control control;
    Stream out(pair.client,control.token());
    out.protect(false,{},false);
    out.apply_control(&control);
    const Progress progress=[&](const ProgressInfo& info){check(info.done==info.transferred&&info.done<=total);};
    Meter meter{progress,total};
    std::vector<char> buffer(blockSize);
    calls=background=0;delayMs=delay;failAt=fault;
    bool failed=false;
    const auto start=Clock::now();
    try{
        if(pipeline)check(send_payload(out,file,total,buffer,control,meter,0,rate)==0);
        else{
            check(out.read_number()==0);
            const auto block=rate?rate/125:blockSize;
            for(size_t sent=0;sent<total;){
                const auto count=read_file(file,Bytes(buffer).first(std::min(block,total-sent)));
                if(rate)control.pace(count,rate);
                out.write(Data(buffer).first(count));
                sent+=count;
                meter.update(sent,count);
            }
        }
    }catch(const Error& e){
        check(fault&&e.message.find(L"(30)")!=std::wstring::npos);
        failed=true;
    }
    sink.join();
    auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    auto expected=fault?(fault-1)*blockSize:total;
    check(failed==bool(fault)&&meter.transferred==expected&&!memcmp(got.data(),data.data(),expected));
    if(pipeline&&delay&&fault!=1)check(background.load()>0);
    return {ms,calls.load(),background.load()};
}
void blocked_read(bool abort){
    HANDLE input{},output{};
    check(CreatePipe(&input,&output,nullptr,0));
    File in(input),out(output);
    stall=input;calls=background=failAt=0;delayMs=2;
    Control control;
    std::jthread transfer([&]{
        sender=GetCurrentThreadId();
        std::vector<char> buffer(blockSize);
        const auto path=fs::temp_directory_path()/(L"fw3-blocked-"+std::to_wstring(GetCurrentProcessId()));
        File f(CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_FLAG_DELETE_ON_CLOSE,nullptr));
        write_file(f,buffer);write_file(f,buffer);
        check(SetFilePointerEx(f,{},nullptr,FILE_BEGIN));
        PayloadReader reader(f,buffer,control.token());
        check(reader.next(8*blockSize).size()==blockSize);
        check(reader.next(7*blockSize).size()==blockSize);
        check(WaitForSingleObject(waiting,1000)==WAIT_OBJECT_0);
        Sleep(30);
        if(abort)return;
        control.cancel();
        try{reader.next(6*blockSize);check(false);}
        catch(const Error& e){check(e.message.find(L"취소")!=std::wstring::npos);}
    });
    auto result=WaitForSingleObject(transfer.native_handle(),1000);
    out.close();
    transfer.join();
    stall=nullptr;
    check(result==WAIT_OBJECT_0&&background==1);
}
void run(){
    Network network;
    File signal(CreateEventW(nullptr,FALSE,FALSE,nullptr));
    File clock(CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS));
    waiting=signal;timer=clock;sender=GetCurrentThreadId();
    for(auto delay:{0u,3u}){
        std::vector<double> sample[2];
        for(unsigned i=0;i<10;++i){
            bool pipeline=i%4==1||i%4==2;
            auto result=exercise(pipeline,delay);
            check(result.reads==25);
            sample[pipeline].push_back(result.ms);
        }
        for(auto& s:sample)std::ranges::sort(s);
        std::printf("24 MiB+719 delay %u ms median sequential %.2f ms overlap %.2f ms\n",delay,sample[0][2],sample[1][2]);
    }
    for(bool pipeline:{false,true}){
        auto r=exercise(pipeline,3,4*blockSize);
        std::printf("limited pipeline=%d %.2f ms reads=%u async=%u\n",pipeline,r.ms,r.reads,r.async);
        check(r.ms>480 && (!pipeline||r.reads==8));
    }
    for(unsigned n:{1,3,4,25})exercise(true,3,0,n);
    blocked_read(false);blocked_read(true);
    std::puts("PASS byte order, rate, short tail, read fault, cancel and shutdown during blocked prefetch");
}
}
int main(){fw3::transfer::run();}

