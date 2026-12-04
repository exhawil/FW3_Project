#pragma once

#include "Fw3ListKeyboard.hpp"

#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <new>
#include <string>

namespace fw3::ui {
namespace list_input_profile {
using SelectedRow = int (*)(HWND) noexcept;
struct Sample {
    unsigned key{}, queueMs{};
    int before{}, after{};
    LONGLONG start{}, dispatch{}, paint{-1};
    int dequeuedMs{-1};
    LONGLONG dequeuedAt{}, priorWork{};
    unsigned repeat{}, held{}, priorMessage{};
};

struct Trace {
    std::wstring path;
    const char* list;
    SelectedRow selected{};
    LONGLONG frequency{};
    std::array<Sample,4096> samples{};
    size_t count{}, painted{};
};

inline LONGLONG ticks() noexcept {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

struct Pump {
    unsigned clients{};
    const MSG* message{};
    LONGLONG entered{}, frequency{}, lastSlowEnd{}, lastSlowDuration{};
    DWORD dequeued{};
    unsigned lastSlowMessage{};
};
inline thread_local Pump pump;

class PumpSample {
public:
    explicit PumpSample(const MSG& message) noexcept {
        if (!pump.clients) return;
        pump.dequeued = GetTickCount();
        pump.entered = ticks();
        pump.message = &message;
        message_ = message.message;
    }
    PumpSample(const PumpSample&) = delete;
    PumpSample& operator=(const PumpSample&) = delete;
    ~PumpSample() {
        if (!message_) return;
        const auto end = ticks();
        const auto duration = end - pump.entered;
        if (duration > pump.frequency / 100) {
            pump.lastSlowEnd = end;
            pump.lastSlowDuration = duration;
            pump.lastSlowMessage = message_;
        }
        pump.message = nullptr;
    }
private:
    UINT message_{};
};

inline void write(const Trace& trace) noexcept {
    if (!trace.count) return;
    const auto file = CreateFileW(trace.path.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE,
        nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    LARGE_INTEGER size{};
    DWORD written{};
    if (GetFileSizeEx(file,&size) && !size.QuadPart) {
        constexpr char header[] = "list,key,queue_ms,dispatch_us,paint_us,before,after,"
            "dequeued_ms,after_dequeue_us,repeat,held,prior_msg,prior_us,at_us\r\n";
        WriteFile(file,header,sizeof(header)-1,&written,nullptr);
    }
    const auto elapsed = [&](LONGLONG end,LONGLONG start) {
        return end < 0 ? -1LL : (end-start)*1'000'000/trace.frequency;
    };
    for (size_t i=0; i<trace.count; ++i) {
        const auto& s = trace.samples[i];
        char line[192]{};
        const auto length = std::snprintf(line,sizeof(line),"%s,%u,%u,%lld,%lld,%d,%d,%d,%lld,%u,%u,%u,%lld,%lld\r\n",
            trace.list,s.key,s.queueMs,elapsed(s.dispatch,s.start),elapsed(s.paint,s.start),s.before,s.after,
            s.dequeuedMs,s.dequeuedAt ? elapsed(s.start,s.dequeuedAt) : -1LL,
            s.repeat,s.held,s.priorMessage,elapsed(s.priorWork,0),elapsed(s.start,trace.samples.front().start));
        if (length > 0 && length < sizeof(line)) WriteFile(file,line,static_cast<DWORD>(length),&written,nullptr);
    }
    CloseHandle(file);
}

inline LRESULT CALLBACK observe(HWND list,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR data) {
    auto& trace = *reinterpret_cast<Trace*>(data);
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(list,observe,id);
        --pump.clients;
        std::unique_ptr<Trace> final(&trace);
        write(*final);
        return DefSubclassProc(list,message,wp,lp);
    }
    if (message == WM_KEYDOWN && list_keyboard::navigation_key(wp) && trace.count < trace.samples.size()) {
        auto& sample = trace.samples[trace.count++];
        const auto age = static_cast<LONG>(GetTickCount()-static_cast<DWORD>(GetMessageTime()));
        sample.key = static_cast<unsigned>(wp);
        sample.queueMs = static_cast<unsigned>(std::max(age,0L));
        sample.start = ticks();
        sample.repeat = LOWORD(lp);
        sample.held = (static_cast<DWORD>(lp) >> 30) & 1;
        if (pump.message && pump.message->hwnd == list && pump.message->message == message &&
            pump.message->wParam == wp) {
            sample.dequeuedMs = std::max(static_cast<LONG>(pump.dequeued-pump.message->time),0L);
            sample.dequeuedAt = pump.entered;
            if (sample.start - pump.lastSlowEnd < pump.frequency) {
                sample.priorMessage = pump.lastSlowMessage;
                sample.priorWork = pump.lastSlowDuration;
            }
        }
        const auto selected = [&] { return trace.selected ? trace.selected(list) : ListView_GetNextItem(list,-1,LVNI_FOCUSED); };
        sample.before = selected();
        const auto result = DefSubclassProc(list,message,wp,lp);
        sample.after = selected();
        sample.dispatch = ticks();
        return result;
    }
    if (message == WM_PAINT && trace.painted < trace.count) {
        const auto result = DefSubclassProc(list,message,wp,lp);
        const auto paintedAt = ticks();
        while (trace.painted < trace.count) trace.samples[trace.painted++].paint = paintedAt;
        return result;
    }
    return DefSubclassProc(list,message,wp,lp);
}
}

using ListInputPumpSample = list_input_profile::PumpSample;

inline bool profile_list_input(HWND list,const char* name,list_input_profile::SelectedRow selected = nullptr) noexcept {
    const auto length = GetEnvironmentVariableW(L"FW3_LIST_INPUT_PROFILE",nullptr,0);
    if (!length || length > 32768) return false;
    try {
        std::wstring path(length,L'\0');
        const auto copied = GetEnvironmentVariableW(L"FW3_LIST_INPUT_PROFILE",path.data(),length);
        if (!copied || copied >= length) return false;
        path.resize(copied);
        LARGE_INTEGER frequency{};
        if (!QueryPerformanceFrequency(&frequency) || !frequency.QuadPart) return false;
        auto trace = std::make_unique<list_input_profile::Trace>();
        trace->path = std::move(path);
        trace->list = name;
        trace->selected = selected;
        trace->frequency = frequency.QuadPart;
        if (SetWindowSubclass(list,list_input_profile::observe,1,reinterpret_cast<DWORD_PTR>(trace.get()))) {
            auto& pump = list_input_profile::pump;
            ++pump.clients;
            pump.frequency = frequency.QuadPart;
            (void)trace.release();
            return true;
        }
    } catch (...) {}
    return false;
}
}
