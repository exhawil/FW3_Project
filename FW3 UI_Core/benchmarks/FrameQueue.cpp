#include "Fw3Ui.hpp"
#include <chrono>
#include <cstdio>
#include <vector>
#include <thread>

namespace ui=fw3::ui;

namespace {
constexpr UINT filler=WM_APP+1, first=WM_APP+20;
struct Probe {
    std::vector<ui::PaneFrameRequest> slots;
    unsigned accepted{},stale{},wrong{},notified{};
    int value{};

    static LRESULT CALLBACK proc(HWND w,UINT m,WPARAM a,LPARAM b,UINT_PTR,DWORD_PTR ref) {
        auto& self=*reinterpret_cast<Probe*>(ref);
        if (m>=first && m-first<self.slots.size()) {
            if (InSendMessageEx(nullptr)&ISMEX_NOTIFY) ++self.notified;
            const auto result=self.slots[m-first].take(a);
            if (!result) ++self.stale;
            else if (*result!=self.value) ++self.wrong;
            else ++self.accepted;
            return 0;
        }
        return DefSubclassProc(w,m,a,b);
    }

    void pump(HWND w,ULONGLONG timeout) {
        const auto end=GetTickCount64()+timeout;
        do {
            MSG msg{};
            while (PeekMessageW(&msg,w,first,first+static_cast<UINT>(slots.size())-1,PM_REMOVE))
                DispatchMessageW(&msg);
            if (accepted>=slots.size()) break;
            MsgWaitForMultipleObjectsEx(0,nullptr,5,QS_SENDMESSAGE|QS_POSTMESSAGE,0);
        } while (GetTickCount64()<end);
    }
};

int run(unsigned count,bool full,HANDLE waiting=nullptr,HANDLE resume=nullptr) {
    Probe probe;
    probe.slots.resize(count);
    const auto w=CreateWindowExW(0,WC_STATICW,L"",0,0,0,0,0,HWND_MESSAGE,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!w) return 1;
    struct Owner { HWND w; ~Owner() { DestroyWindow(w); } } owner{w};
    if (!SetWindowSubclass(w,Probe::proc,1,reinterpret_cast<DWORD_PTR>(&probe))) return 2;
    // Only this test thread's private message queue is filled.
    unsigned queued=0;
    if (full) {
        while (queued<100000 && PostMessageW(w,filler,0,0)) ++queued;
        if (queued==100000 || GetLastError()!=ERROR_NOT_ENOUGH_QUOTA) return 3;
    }
    probe.value=42;
    const auto begin=std::chrono::steady_clock::now();
    for (unsigned i=0;i<count;++i) {
        auto& slot=probe.slots[i];
        if (!slot.request(w,first+i,-1) || !slot.request(w,first+i,42)) return 4;
    }
    const auto us=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-begin).count();
    if (waiting) {
        // The saturated thread must not have to dispatch its messages for
        // another UI thread to receive frames from the same shared batch.
        if (!SetEvent(waiting) || WaitForSingleObject(resume,5000)!=WAIT_OBJECT_0) return 9;
    }
    if (full) {
        probe.pump(w,250);
        MSG msg{};
        unsigned removed=0;
        while (PeekMessageW(&msg,w,filler,filler,PM_REMOVE)) ++removed;
        if (queued!=removed) return 5;
    }
    probe.pump(w,500);
    const auto firstPass=probe.accepted;
    probe.accepted=0;
    probe.value=73;
    for (unsigned i=0;i<count;++i)
        if (!probe.slots[i].request(w,first+i,73)) return 6;
    probe.pump(w,500);
    std::printf("queued %u requests %u submit_us %.1f delivered %u next %u stale %u wrong %u notify %u\n",
        queued,count,us,firstPass,probe.accepted,probe.stale,probe.wrong,probe.notified);
    return firstPass==count && probe.accepted==count && !probe.wrong && !probe.stale ? 0 : 7;
}
}

int wmain() {
    INITCOMMONCONTROLSEX controls{sizeof(controls),ICC_STANDARD_CLASSES};
    if (!InitCommonControlsEx(&controls)) return 8;
    if (const int rc=run(32,false)) return rc;
    if (const int rc=run(8192,false)) return rc;
    if (const int rc=run(32,true)) return rc;
    struct Event {
        HANDLE h=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        ~Event() { if (h) CloseHandle(h); }
    } waiting,resume;
    if (!waiting.h || !resume.h) return 10;
    int other=0;
    std::thread blocked([&] { other=run(65,true,waiting.h,resume.h); });
    const int mainResult=WaitForSingleObject(waiting.h,5000)==WAIT_OBJECT_0 ? run(257,false) : 11;
    SetEvent(resume.h);
    blocked.join();
    return mainResult ? mainResult : other;
}
