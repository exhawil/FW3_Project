// Exercise real Schannel receive_payload with a controlled per-write delay.
#include <winsock2.h>
#include <atomic>
#include <thread>
#include <chrono>
static std::atomic<unsigned> writes, offThread;
static DWORD receiver;
static int delayMs;
static HANDLE timer;
static unsigned failWrite;
static BOOL WINAPI measured_write(HANDLE h, LPCVOID p, DWORD n, LPDWORD done, LPOVERLAPPED ov) {
    const auto seq = ++writes;
    if (seq == 3) writes.notify_all();
    if (GetCurrentThreadId() != receiver) ++offThread;
    if (delayMs) {
        LARGE_INTEGER due{};
        due.QuadPart = -delayMs * 10000LL;
        if (!SetWaitableTimer(timer, &due, 0, nullptr, nullptr, FALSE) ||
            WaitForSingleObject(timer, 1000) != WAIT_OBJECT_0) std::abort();
    }
    if (seq == failWrite) { SetLastError(ERROR_DISK_FULL); return FALSE; }
    return WriteFile(h,p,n,done,ov);
}
#define FW3_TRANSFER_APP_VERSION "test"
#define WriteFile measured_write
#include "transfer.cpp"
#undef WriteFile
#include "loopback.hpp"

namespace fw3::transfer {
double exercise(int delay, unsigned failure = 0, bool disconnect = false, bool cancel = false) {
    Pair pair;
    configure_transfer(pair.client);
    configure_transfer(pair.server);
    constexpr size_t total = 24 * blockSize + 719;
    const auto cutoff = disconnect ? 5 * blockSize + 123 : total;
    const auto path = fs::temp_directory_path() / (L"fw3-disk-test-" + std::to_wstring(GetCurrentProcessId()));
    File file(CreateFileW(path.c_str(), GENERIC_READ|GENERIC_WRITE,0,nullptr,CREATE_NEW,
        FILE_FLAG_SEQUENTIAL_SCAN | FILE_FLAG_DELETE_ON_CLOSE,nullptr));
    check(file.value != INVALID_HANDLE_VALUE);
    std::vector<char> data(total+1);
    for (size_t i=0;i<data.size();++i) data[i]=char(i*7 + i/blockSize);
    Control stop;
    std::jthread sender([&] {
        try {
            Stream out(pair.client,{});
            out.protect(false,{},false);
            check(out.read_number()==0);
            out.write(Data(data).first(cutoff + (disconnect ? 0 : 1)));
            if (disconnect) shutdown(pair.client,SD_SEND);
        } catch(const Error&) { check(failure || cancel); }
    });
    Stream in(pair.server,stop.token());
    in.protect(true,{},false);
    in.apply_control(&stop);
    receiver = GetCurrentThreadId();
    writes = offThread = 0;
    failWrite = failure;
    delayMs = delay;
    PayloadBuffer scratch;
    const Progress progress;
    Meter meter{progress,total};
    std::jthread canceller;
    if (cancel) canceller = std::jthread([&] {
        for (auto seen=writes.load();seen<3;seen=writes.load()) writes.wait(seen);
        stop.cancel();
    });
    auto begin=Clock::now();
    try {
        check(receive_payload(in,file,total,scratch,stop.token(),meter,0)==0);
        check(!disconnect && !failure && !cancel && in.get()==data[total]);
    } catch(const Error& error) {
        shutdown(pair.server,SD_BOTH);
        check(disconnect || failure || cancel);
        if(failure) check(error.message.find(L"(112)")!=std::wstring::npos);
        if(cancel) check(stop.token().stop_requested());
    }
    const double ms=std::chrono::duration<double,std::milli>(Clock::now()-begin).count();
    sender.join();
    const auto actual=file_size(file);
    if(delay && failure==4) check(offThread>0);
    if(cancel) check(actual>=2*blockSize && actual<total);
    else check(actual == (failure ? (failure-1)*blockSize : cutoff));
    check(SetFilePointerEx(file,{},nullptr,FILE_BEGIN));
    std::vector<char> saved(actual);
    check(read_file(file,saved)==actual && !memcmp(data.data(),saved.data(),actual));
    std::printf("delay=%d fail=%u disconnect=%d cancel=%d bytes=%llu offThread=%u ms=%.2f\n",
        delay,failure,disconnect,cancel,actual,offThread.load(),ms);
    if (disconnect) {
        check(SetFilePointerEx(file,{},nullptr,FILE_BEGIN));
        Pair retry;
        std::jthread resume([&] {
            Stream out(retry.client,{});
            out.protect(false,{},false);
            check(out.read_number()==actual);
            Digest prefix{};
            out.read(prefix);
            Sha256 hash;
            hash.add(Data(data).first(actual));
            check(prefix == hash.digest());
            out.put('C');
            out.write(Data(data).subspan(actual));
        });
        Stream input(retry.server,{});
        input.protect(true,{},false);
        const Progress report = [&](const ProgressInfo& info) {
            check(info.done>=actual && info.done<=file_size(file));
            check(info.transferred==info.done-actual);
        };
        Meter resumed{report,total};
        check(receive_payload(input,file,total,scratch,{},resumed,0)==actual);
        check(resumed.transferred==total-actual && input.get()==data[total]);
        check(SetFilePointerEx(file,{},nullptr,FILE_BEGIN));
        saved.resize(total);
        check(read_file(file,saved)==total && !memcmp(data.data(),saved.data(),total));
        std::puts("PASS partial write, TLS resume prefix, committed progress and next record");
    }
    return ms;
}
}
int main(){
    using namespace fw3::transfer;
    Network network;
    timer=CreateWaitableTimerExW(nullptr,nullptr,CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,TIMER_ALL_ACCESS);
    check(timer!=nullptr);
    exercise(3,4);
    exercise(3,0,true);
    exercise(3,0,false,true);
    for(int delay:{0,3}){
        std::vector<double> times;
        for(int i=0;i<5;++i) times.push_back(exercise(delay));
        std::ranges::sort(times);
        std::printf("delay=%d median=%.2f ms\n",delay,times[2]);
    }
    CloseHandle(timer);
}
