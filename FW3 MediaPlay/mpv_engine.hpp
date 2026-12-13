#pragma once
#include "mpv_runtime.hpp"
#include "dependencies/mpv_client.h"
#include <optional>
#include <array>
#include <chrono>
#include <string>
#include <vector>

namespace fw3::media {
std::string utf8(std::wstring_view value);

struct Chapter {
    long long startMs;
    std::wstring title;
};

struct Track {
    int id;
    std::wstring name;
    bool selected;
    std::wstring external;
};

class MpvEngine {
    friend class Motion;
public:
    MpvEngine() = default;
    MpvEngine(const MpvEngine&) = delete;
    MpvEngine& operator=(const MpvEngine&) = delete;
    ~MpvEngine();
    bool initialize(HMODULE module, HWND owner, HWND surface);
    bool preview_from(const MpvEngine& player, HWND owner, HWND surface);
    explicit operator bool() const { return handle_ != nullptr; }
    const mpv_event* poll();
    bool command(std::initializer_list<std::string> args, uint64_t tag = 0);
    bool set(const char* property, const std::string& value);
    bool set_shaders(std::vector<std::string> paths);
    std::wstring text(const char* property) const;
    double number(const char* property, double fallback = 0) const;
    bool flag(const char* property) const;
    std::optional<ULONG> count(const char* property) const;
    std::vector<Track> tracks(const char* type) const;
    std::vector<Chapter> chapters() const;
    void close();
    void monitor_clock(bool enabled);
    std::optional<double> clock_jitter_ms() const;
private:
    void clock_event(const mpv_event& event);
    std::array<double,120> intervals_{};
    size_t intervalCount_{},intervalIndex_{};
    double lastPts_{-1},clockSpeed_{1};
    std::chrono::steady_clock::time_point lastTick_{};
    bool monitoring_{};
    HMODULE module_{};
    mpv_handle* handle_{};
    decltype(&mpv_get_property) get_{};
    decltype(&mpv_get_property_string) string_{};
    decltype(&mpv_free) free_{};
    decltype(&mpv_set_property_string) set_{};
    decltype(&mpv_command_async) command_{};
    decltype(&mpv_wait_event) wait_{};
    decltype(&mpv_terminate_destroy) destroy_{};
    decltype(&mpv_set_wakeup_callback) wake_{};
};
}
