#include "Fw3Ui.hpp"
#include "Fw3IpcClient.hpp"
#include <objbase.h>
#include <array>
#include <chrono>
#include <cstdio>
#include <cwchar>
#include <thread>

namespace ipc=fw3::ipc;
using Clock=std::chrono::steady_clock;
using ipc::Handle;
static double elapsed(Clock::time_point start) {
    return std::chrono::duration<double,std::milli>(Clock::now()-start).count();
}

static Handle connect(ipc::Target target) {
    auto path=ipc::endpoint(target.pid,target.window);
    Handle pipe(nullptr,CloseHandle);
    if (!WaitNamedPipeW(path.c_str(),2000)) return pipe;
    auto p=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,
                       SECURITY_SQOS_PRESENT|SECURITY_IDENTIFICATION,nullptr);
    if (p!=INVALID_HANDLE_VALUE) pipe.reset(p);
    return pipe;
}

// The parent deliberately withholds UI dispatch until this client exits.
static int peer(wchar_t** argv) {
    ipc::Target target{reinterpret_cast<HWND>(_wcstoui64(argv[3],nullptr,10)),wcstoul(argv[2],nullptr,10)};
    Handle signal(OpenEventW(SYNCHRONIZE,FALSE,argv[4]),CloseHandle);
    auto pipe=connect(target);
    DWORD n{};
    if (!signal || !pipe || !WriteFile(pipe.get(),"record",6,&n,nullptr) || n!=6) return 10;
    return WaitForSingleObject(signal.get(),4000)==WAIT_OBJECT_0 ? 0 : 11;
}

static void drain() {
    MSG msg{};
    while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) DispatchMessageW(&msg);
}

static bool disconnect(ipc::Target t,int& records) {
    GUID id{};
    wchar_t name[39]{},exe[32768]{};
    if (FAILED(CoCreateGuid(&id)) || !StringFromGUID2(id,name,39) ||
        !GetModuleFileNameW(nullptr,exe,32768)) return false;
    Handle queued(CreateEventW(nullptr,TRUE,FALSE,name),CloseHandle);
    auto args=L"test --peer "+std::to_wstring(t.pid)+L" "+std::to_wstring(UINT_PTR(t.window))+L" "+name;
    STARTUPINFOW startup{};
    startup.cb=sizeof(startup);
    PROCESS_INFORMATION pi{};
    if (!queued || !CreateProcessW(exe,args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
                                    nullptr,nullptr,&startup,&pi)) return false;
    CloseHandle(pi.hThread);
    Handle process(pi.hProcess,CloseHandle);
    const auto dispatch=RegisterWindowMessageW(L"FW3.UI.IPC.Dispatch.1");
    MSG msg{};
    auto start=Clock::now();
    while (!PeekMessageW(&msg,t.window,dispatch,dispatch,PM_NOREMOVE) && elapsed(start)<3500) Sleep(1);
    SetEvent(queued.get());
    DWORD code{};
    if (WaitForSingleObject(process.get(),5000)!=WAIT_OBJECT_0 || !GetExitCodeProcess(process.get(),&code)
        || code || msg.message!=dispatch) return false;
    start=Clock::now();
    const bool available=WaitNamedPipeW(ipc::endpoint(t.pid,t.window).c_str(),1000)!=FALSE;
    auto ms=elapsed(start);
    drain();
    std::printf("available=%d wait_ms=%.3f stale=%d\n",available,ms,records);
    return available && !records;
}

struct State {
    int records{};
    Handle started{CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle};
    Handle finished{CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle};
    static void handle(void* context,std::string_view cmd,ipc::Reply& reply) {
        auto& state=*static_cast<State*>(context);
        if (cmd=="record") ++state.records;
        if (cmd=="modal") {
            SetEvent(state.started.get());
            HANDLE end=state.finished.get();
            auto start=Clock::now();
            while (elapsed(start)<4500 &&
                   MsgWaitForMultipleObjectsEx(1,&end,4500,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0+1)
                drain();
        }
        reply.json=cmd;
    }
};

static bool nested(ipc::Target t, State& state) {
    bool busy=false;
    std::thread worker([&]{
        auto pipe=connect(t);
        DWORD n{};
        if (pipe && WriteFile(pipe.get(),"modal",5,&n,nullptr) && n==5 &&
            WaitForSingleObject(state.started.get(),3000)==WAIT_OBJECT_0) {
            pipe.reset();
            try { (void)ipc::call(t,"record"); }
            catch (const std::exception& e) { busy=std::string_view(e.what()).find("session busy")!=std::string_view::npos; }
        }
        SetEvent(state.finished.get());
    });
    HANDLE end=state.finished.get();
    while (MsgWaitForMultipleObjectsEx(1,&end,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0+1)
        drain();
    worker.join();
    std::printf("nested_busy=%d records=%d\n",busy,state.records);
    return busy && !state.records;
}

static bool calls(ipc::Target t) {
    Handle done(CreateEventW(nullptr,TRUE,FALSE,nullptr),CloseHandle);
    if (!done) return false;
    bool ok=false;
    std::thread worker([&]{
        try {
            std::array<double,201> samples{};
            for (auto& ms:samples) {
                const auto start=Clock::now();
                auto result=ipc::call(t,"status");
                ms=elapsed(start);
                if (!result.starts_with("{\"protocol\":1,")) throw std::runtime_error("status");
            }
            std::sort(samples.begin(),samples.end());
            std::printf("status_ms=%.3f/%.3f/%.3f\n",samples[100],samples[190],samples[198]);
            ok=ipc::call(t,std::string(ipc::limit,'Z'))==std::string(ipc::limit,'Z');
        } catch (const std::exception& e) { std::printf("error=%s\n",e.what()); }
        SetEvent(done.get());
    });
    HANDLE event=done.get();
    while (MsgWaitForMultipleObjectsEx(1,&event,INFINITE,QS_ALLINPUT,MWMO_INPUTAVAILABLE)==WAIT_OBJECT_0+1)
        drain();
    worker.join();
    std::printf("full_message=%d\n",ok);
    return ok;
}

int wmain(int argc,wchar_t** argv) {
    if (argc==5 && !wcscmp(argv[1],L"--peer")) return peer(argv);
    const bool statusOnly=argc==3 && !wcscmp(argv[2],L"--status");
    if ((argc!=2 && !statusOnly) || wcscmp(argv[1],L"--window")) return 1;
    const auto host=CreateWindowW(WC_STATICW,L"IPC test",WS_POPUP,0,0,100,100,nullptr,nullptr,nullptr,nullptr);
    if (!host) return 2;
    fw3::ui::prepare_window(host,nullptr,SW_HIDE);
    State state;
    if (!state.started || !state.finished) return 3;
    ipc::extend(host,&state,"",State::handle);
    const ipc::Target t{host,GetCurrentProcessId()};
    if (statusOnly) {
        const bool valid=calls(t);
        DestroyWindow(host);
        return valid ? 0 : 4;
    }
    bool ok=disconnect(t,state.records);
    ok &= nested(t,state);
    ok &= calls(t);
    auto selfStart=Clock::now();
    bool rejected=false;
    try { (void)ipc::call(t,"status"); }
    catch (const std::exception&) { rejected=true; }
    const auto selfMs=elapsed(selfStart);
    std::printf("self_rejected=%d wait_ms=%.3f\n",rejected,selfMs);
    ok &= rejected && selfMs<250;
    drain();
    auto idle=connect(t);
    auto start=Clock::now();
    DestroyWindow(host);
    const auto closeMs=elapsed(start);
    std::printf("idle=%d close_ms=%.3f\n",bool(idle),closeMs);
    return ok && idle && closeMs<1000 && !state.records ? 0 : 3;
}
