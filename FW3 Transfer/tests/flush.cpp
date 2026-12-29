// Schannel loopback. Keep real writes and flushes, control only the delay
// and whether Windows can allocate pool work for a folder.
#include <winsock2.h>
#include <atomic>
#include <thread>
#include <chrono>
static std::atomic<unsigned> calls, busy, background;
static unsigned failAt;
static DWORD mainThread;
static bool delayed, serial;
static std::stop_source* cancel;
static BOOL WINAPI measured_flush(HANDLE file) {
    auto index=++calls;
    if (GetCurrentThreadId()!=mainThread) ++background;
    if (++busy>2) std::abort();
    if (delayed) {
        HANDLE timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
        LARGE_INTEGER due{};
        due.QuadPart=-30000;
        if(!timer || !SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE) ||
           WaitForSingleObject(timer,2000)!=WAIT_OBJECT_0) std::abort();
        CloseHandle(timer);
    }
    if(cancel && index==4) cancel->request_stop();
    --busy;
    if(index==failAt){SetLastError(ERROR_DISK_FULL);return FALSE;}
    return FlushFileBuffers(file);
}
static PTP_WORK WINAPI allocate_work(PTP_WORK_CALLBACK fn,void* data,PTP_CALLBACK_ENVIRON env){
    return serial ? nullptr : CreateThreadpoolWork(fn,data,env);
}
#define FW3_TRANSFER_APP_VERSION "test"
#define FlushFileBuffers measured_flush
#define CreateThreadpoolWork allocate_work
#include "transfer.cpp"
#undef CreateThreadpoolWork
#undef FlushFileBuffers
#include "loopback.hpp"

namespace fw3::transfer {
double exercise(const fs::path& root, unsigned index, bool fallback, bool slow, unsigned fail=0, bool stop=false) {
    constexpr size_t count=24;
    const auto dest=root/std::to_wstring(index);
    check(fs::create_directory(dest));
    auto source=prepare_source(root/L"tree",{},true);
    const Offer offer{L"127.0.0.1",source.filename,source.total,true,std::string(64,'7')};
    const auto stage=dest/staging_name(staging_key(offer.deviceId,source.id,source.total,offer.name),true);
    Pair pair;
    std::jthread sender([&]{
        Stream out(pair.client,{});
        out.protect(false,{},false);
        out.write_fields({encode_number(source.listing.manifest.size()),source.listing.manifest});
        check(out.get()=='M');
        std::string data;
        for(auto& item:source.listing.items){
            check(out.read_number()==0);
            data+=std::string(item.size,char(item.size));
        }
        out.write(data);
    });
    Stream in(pair.server,{});
    in.protect(true,{},false);
    Progress progress;
    Meter meter{progress,source.total};
    PayloadBuffer buffer;
    std::stop_source control;
    cancel=stop?&control:nullptr;
    calls=busy=background=0;
    delayed=slow;
    serial=fallback;
    failAt=fail;
    mainThread=GetCurrentThreadId();
    auto start=Clock::now();
    try {
        const auto result=receive_tree(in,dest,offer,source.id,control.get_token(),meter,buffer);
        check(!fail && !stop && calls==count && result.path.filename()==source.filename);
    }catch(const Error& error){
        check((fail && error.message.find(L"(112)")!=std::wstring::npos) || (stop && control.stop_requested()));
    }
    auto elapsed=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    check(!busy);
    if(slow)check(fallback ? background==0 : background>0);
    if(stop || fail){
        check(!fs::exists(dest/source.filename) && fs::is_directory(stage));
        fs::remove_all(stage);
    }else{
        check(!fs::exists(stage));
        for(auto& item:source.listing.items){
            std::ifstream input(dest/source.filename/item.path,std::ios::binary);
            check(input.good() && std::string(std::istreambuf_iterator<char>(input),{})==std::string(item.size,char(item.size)));
        }
    }
    return elapsed;
}
void run_flush(){
    Network network;
    const auto root=fs::temp_directory_path()/(L"fw3-flush-"+std::to_wstring(GetCurrentProcessId()));
    check(fs::create_directory(root));
    struct Cleanup{fs::path root;~Cleanup(){std::error_code e;fs::remove_all(root,e);}} cleanup{root};
    check(fs::create_directory(root/L"tree"));
    for(unsigned i=0;i<24;++i){
        std::ofstream file(root/L"tree"/(std::to_wstring(i)+L".bin"),std::ios::binary);
        file<<std::string(i,char(i));
    }
    unsigned seq=0;
    for(bool slow:{false,true}){
        std::array<double,21> sync{},async{};
        for(size_t i=0;i<sync.size();++i)for(bool reverse:{false,true}){
            const bool serial=reverse^(i%2!=0);
            (serial?sync:async)[i]=exercise(root,++seq,serial,slow);
        }
        std::ranges::sort(sync);
        std::ranges::sort(async);
        std::printf("PASS delay=%d ms 21 pairs 24 files median serial=%.2f adaptive=%.2f ms\n",slow?3:0,sync[10],async[10]);
    }
    exercise(root,++seq,false,true,4);
    exercise(root,++seq,false,true,24);
    exercise(root,++seq,false,true,0,true);
    std::puts("PASS failed middle/final flush, cancellation, handle cleanup and no partial publication");
}
}
int main(){fw3::transfer::run_flush();}
