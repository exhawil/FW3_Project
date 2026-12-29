#pragma once
#include <windows.h>

namespace fw3::preview {
// The process handle must outlive the timer. Killing this one preview unblocks
// a synchronous pipe transfer even if the decoder never returns a result.
struct Deadline {
    Deadline(const Deadline&) = delete;
    Deadline& operator=(const Deadline&) = delete;
    HANDLE child;
    PTP_TIMER timer;
    static void CALLBACK expired(PTP_CALLBACK_INSTANCE,void* context,PTP_TIMER) {
        TerminateProcess(context,ERROR_TIMEOUT);
    }
    explicit Deadline(HANDLE process,DWORD timeout) : child(process),
        timer(CreateThreadpoolTimer(expired,process,nullptr)) {
        if (!timer) return;
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(timeout)*10000;
        FILETIME time{due.LowPart,static_cast<DWORD>(due.HighPart)};
        SetThreadpoolTimer(timer,&time,0,0);
    }
    ~Deadline() {
        if (timer) {
            SetThreadpoolTimer(timer,nullptr,0,0);
            WaitForThreadpoolTimerCallbacks(timer,TRUE);
            CloseThreadpoolTimer(timer);
        }
        if (WaitForSingleObject(child,0) == WAIT_TIMEOUT) TerminateProcess(child,ERROR_CANCELLED);
    }
};

}
