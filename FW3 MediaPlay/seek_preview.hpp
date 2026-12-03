#pragma once

#include "preview_surface.hpp"

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

namespace fw3::media {

inline constexpr UINT seek_preview_ready = WM_APP + 5;
inline constexpr UINT seek_preview_finished = WM_APP + 6;
inline constexpr DWORD seek_preview_handoff_ms = 700;

class SeekPreview {
public:
    struct Result {
        Microsoft::WRL::ComPtr<IDXGISwapChain1> output;
        double requested{};
        LONGLONG submittedAt{};
        bool warmup{};
    };

    bool request(HWND owner, WPARAM generation, double seconds, double rate, bool warmup = false);
    std::optional<double> resume(WPARAM generation, double seconds, bool waitForNativeFrame);
    LONGLONG resume_present_time();
    void cancel();
    void set_file(const wchar_t* path);
    std::optional<Result> take(WPARAM generation);

private:
    struct Request {
        HWND owner;
        WPARAM generation;
        double seconds, rate;
        bool warmup;
    };
    struct Release {
        std::chrono::steady_clock::time_point deadline;
        LONGLONG timestamp;
    };
    struct CloseSignal {
        void operator()(HANDLE handle) const noexcept { CloseHandle(handle); }
    };
    using Signal = std::unique_ptr<void, CloseSignal>;
    void run(std::stop_token stop);
    void notify() noexcept;

    std::mutex mutex_;
    std::condition_variable_any wakeup_;
    std::wstring path_;
    std::optional<Request> pending_;
    std::optional<Release> release_;
    std::optional<double> playingRequest_;
    double playingTime_{};
    LONGLONG resumePresentedAt_{};
    std::optional<Result> ready_;
    WPARAM generation_{};
    bool fileChanged_{};
    Signal wakeSignal_;
    std::jthread thread_;
};

}
