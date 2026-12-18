#include "wheel_scroll.hpp"
#include <Scintilla.h>
#include <algorithm>
#include <cmath>
#include <new>
#include <chrono>
#include <vector>

namespace fw3::text {

void append_scroll_choices(HMENU menu, UINT normal, UINT smooth, bool enabled) {
    AppendMenuW(menu, MF_STRING | (enabled ? 0 : MF_CHECKED), normal, L"일반 스크롤");
    AppendMenuW(menu, MF_STRING | (enabled ? MF_CHECKED : 0), smooth, L"부드러운 스크롤");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
}

namespace {
double clock_ms() {
    using namespace std::chrono;
    return duration<double, std::milli>(steady_clock::now().time_since_epoch()).count();
}

double frame_interval(HMONITOR monitor) {
    MONITORINFOEXW info{};
    info.cbSize = sizeof(info);
    if (!GetMonitorInfoW(monitor, &info)) return 1000.0 / 60;
    // DisplayConfig preserves fractional rates such as 59.94 and 74.97 Hz.
    UINT32 paths{}, modes{};
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &paths, &modes) == ERROR_SUCCESS) {
        std::vector<DISPLAYCONFIG_PATH_INFO> active(paths);
        std::vector<DISPLAYCONFIG_MODE_INFO> mode(modes);
        if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &paths, active.data(), &modes, mode.data(), nullptr) == ERROR_SUCCESS) {
            for (UINT32 i = 0; i < paths; ++i) {
                const auto& path = active[i];
                DISPLAYCONFIG_SOURCE_DEVICE_NAME source{};
                source.header = {DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof(source),
                                 path.sourceInfo.adapterId, path.sourceInfo.id};
                const auto rate = path.targetInfo.refreshRate;
                if (rate.Numerator && rate.Denominator && DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS &&
                    !lstrcmpiW(info.szDevice, source.viewGdiDeviceName))
                    return 1000.0 * rate.Denominator / rate.Numerator;
            }
        }
    }
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    return EnumDisplaySettingsW(info.szDevice, ENUM_CURRENT_SETTINGS, &mode) && mode.dmDisplayFrequency > 1
        ? 1000.0 / mode.dmDisplayFrequency : 1000.0 / 60;
}
}

WheelScroll::~WheelScroll() {
    cancel();
    if (wait_) CloseThreadpoolWait(wait_);
    if (timer_) CloseHandle(timer_);
}

void CALLBACK WheelScroll::ready(PTP_CALLBACK_INSTANCE, void* data, PTP_WAIT, TP_WAIT_RESULT) {
    const auto& motion = *static_cast<WheelScroll*>(data);
    PostMessageW(motion.view_, frame, motion.generation_, 0);
}

void WheelScroll::cancel() {
    if (!total_) return;
    SetThreadpoolWait(wait_, nullptr, nullptr);
    CancelWaitableTimer(timer_);
    WaitForThreadpoolWaitCallbacks(wait_, TRUE);
    ++generation_;
    total_ = applied_ = 0;
}

bool WheelScroll::schedule(double now) {
    // Keep deadlines on the original cadence and skip missed frames instead of queuing them.
    if (next_ <= now) next_ += (1 + std::floor((now - next_) / interval_)) * interval_;
    LARGE_INTEGER due{};
    due.QuadPart = -std::max<LONGLONG>(1, static_cast<LONGLONG>((next_ - now) * 10000));
    if (!SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) return false;
    SetThreadpoolWait(wait_, timer_, nullptr);
    return true;
}

int WheelScroll::start(HWND view, int distance, int offset) {
    if (!distance) return 0;
    const auto monitor = MonitorFromWindow(view, MONITOR_DEFAULTTONEAREST);
    if (monitor != monitor_ || !total_) {
        monitor_ = monitor;
        interval_ = frame_interval(monitor);
    }
    if (!total_) {
        if (!timer_) timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION,
                                                     TIMER_MODIFY_STATE | SYNCHRONIZE);
        if (timer_ && !wait_) wait_ = CreateThreadpoolWait(ready, this, nullptr);
        if (!wait_) return distance - offset;
        view_ = view;
        start_ = lastFrame_ = clock_ms();
        next_ = start_ + interval_;
        total_ = distance - offset;
        if (!schedule(start_)) {
            cancel();
            return distance - offset;
        }
    } else {
        const bool same = (distance > 0) == (total_ > 0);
        total_ = distance + (same ? total_ - applied_ : -offset);
        applied_ = 0;
        // Rebase at the last displayed frame. Rapid wheel events must not
        // keep resetting the elapsed time before any pixels have moved.
        start_ = lastFrame_;
    }
    return 0;
}

int WheelScroll::advance(WPARAM generation) {
    if (!total_ || generation != generation_) return 0;
    const double now = clock_ms();
    lastFrame_ = now;
    const double progress = std::clamp((now - start_) / 110.0, 0.0, 1.0);
    const int position = static_cast<int>(std::lround(total_ * progress * (2 - progress)));
    const int delta = position - applied_;
    applied_ = position;
    if (applied_ == total_ || !schedule(now)) {
        const int remaining = total_ - applied_;
        cancel();
        return delta + remaining;
    }
    return delta;
}

namespace {
struct SourceWheel {
    WheelScroll motion;
    int remainder{}, offset{};
    void reset(HWND view) {
        motion.cancel();
        if (offset) SendMessageW(view, SCI_FW3_SCROLLPIXELS, 0, 0);
        remainder = offset = 0;
    }
};

LRESULT CALLBACK scroll_source(HWND view, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    auto* state = reinterpret_cast<SourceWheel*>(data);
    int delta = 0;
    if (message == WM_MOUSEWHEEL && !(LOWORD(wp) & (MK_CONTROL | MK_SHIFT))) {
        UINT lines = 3;
        SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
        if (lines == WHEEL_PAGESCROLL) lines = static_cast<UINT>(SendMessageW(view, SCI_LINESONSCREEN, 0, 0));
        else lines = std::min(lines, 100u);
        state->remainder -= GET_WHEEL_DELTA_WPARAM(wp) * static_cast<int>(lines);
        const int steps = state->remainder / WHEEL_DELTA;
        state->remainder %= WHEEL_DELTA;
        if (!steps) return 0;
        const int height = static_cast<int>(SendMessageW(view, SCI_TEXTHEIGHT, 0, 0));
        delta = state->motion.start(view, steps * height, state->offset);
    } else if (message == WheelScroll::frame) {
        delta = state->motion.advance(wp);
    } else {
        if (message == WM_VSCROLL || message == WM_KEYDOWN || message == WM_LBUTTONDOWN ||
            message == WM_MOUSEWHEEL || message == WM_SHOWWINDOW || message == SCI_SETZOOM ||
            message == WM_SIZE || message == SCI_FW3_SETSPACING || message == SCI_SETWRAPMODE ||
            message == SCI_CLEARALL || message == SCI_SETTEXT || message == SCI_GOTOPOS ||
            message == SCI_SETFIRSTVISIBLELINE || message == WM_NCDESTROY) {
            state->reset(view);
        }
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(view, scroll_source, id);
            delete state;
        }
        return DefSubclassProc(view, message, wp, lp);
    }
    if (delta) state->offset = static_cast<int>(SendMessageW(view, SCI_FW3_SCROLLPIXELS, 1, delta));
    return 0;
}
}

void set_source_smooth_scroll(HWND view, bool enabled) {
    if (!view) return;
    DWORD_PTR data{};
    const bool attached = GetWindowSubclass(view, scroll_source, 1, &data) != FALSE;
    if (enabled == attached) return;
    if (enabled) {
        auto* state = new (std::nothrow) SourceWheel;
        if (state && !SetWindowSubclass(view, scroll_source, 1, reinterpret_cast<DWORD_PTR>(state))) delete state;
    } else if (RemoveWindowSubclass(view, scroll_source, 1)) {
        auto* state = reinterpret_cast<SourceWheel*>(data);
        state->reset(view);
        delete state;
    }
}

} // namespace fw3::text
