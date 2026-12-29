#pragma once
#include <windows.h>
#include <chrono>

namespace fw3::preview {
// Start isolated selections immediately. During a burst, count the quiet
// period from the last input, including time spent stopping an old provider.
class SelectionTiming {
    using Clock = std::chrono::steady_clock;
    static constexpr auto quiet = std::chrono::milliseconds(65);
    Clock::time_point previous_{};
    Clock::time_point due_{};
public:
    void select() noexcept {
        const auto now = Clock::now();
        due_ = now;
        if (previous_ != Clock::time_point{} && now < previous_ + quiet) {
            // Allow the next repeat plus scheduling jitter. Never extend the
            // original quiet period for slower input.
            const auto gap = now - previous_;
            const auto delay = gap + gap/2 + std::chrono::milliseconds(8);
            due_ += delay < quiet ? delay : quiet;
        }
        previous_ = now;
    }
    Clock::time_point due() const noexcept { return due_; }
};

// A preview image is one complete frame, followed by EOF. Archive readers
// can intentionally stop after a prefix and must not use this check.
inline bool image_eof(HANDLE output) noexcept {
    DWORD received{};
    BYTE trailing{};
    return !ReadFile(output,&trailing,1,&received,nullptr) && GetLastError()==ERROR_BROKEN_PIPE;
}

// The process handle must outlive the timer. Killing this one preview unblocks
// a synchronous pipe transfer even if the decoder never returns a result.
struct Deadline {
    Deadline(const Deadline&) = delete;
    Deadline& operator=(const Deadline&) = delete;
    HANDLE child;
    PTP_TIMER timer;
    ULONGLONG expires;
    static void CALLBACK expired(PTP_CALLBACK_INSTANCE,void* context,PTP_TIMER) {
        TerminateProcess(context,ERROR_TIMEOUT);
    }
    explicit Deadline(HANDLE process,DWORD timeout) : child(process),
        timer(CreateThreadpoolTimer(expired,process,nullptr)),expires(GetTickCount64()+timeout) {
        if (!timer) return;
        LARGE_INTEGER due{};
        due.QuadPart = -static_cast<LONGLONG>(timeout)*10000;
        FILETIME time{due.LowPart,static_cast<DWORD>(due.HighPart)};
        SetThreadpoolTimer(timer,&time,0,0);
    }
    bool exit_code(DWORD& code) const noexcept {
        const auto now=GetTickCount64();
        const DWORD remaining=now<expires ? static_cast<DWORD>(expires-now) : 0;
        return WaitForSingleObject(child,remaining)==WAIT_OBJECT_0 && GetExitCodeProcess(child,&code);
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
