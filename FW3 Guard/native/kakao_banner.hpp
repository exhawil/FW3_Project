#pragma once

#include <windows.h>
#include <vector>

namespace fw3::guard {

[[nodiscard]] bool kakao_banner_enabled();
[[nodiscard]] bool set_kakao_banner_enabled(bool enabled);

class KakaoBanner {
public:
    ~KakaoBanner();
    [[nodiscard]] bool enable(HWND owner, bool enabled);
    bool handle_timer(UINT_PTR id);
    [[nodiscard]] bool enabled() const { return hook_ != nullptr; }

private:
    struct Hidden { HWND window; HWND main; DWORD pid; };
    HWND owner_ = nullptr;
    HWINEVENTHOOK hook_ = nullptr;
    bool scanPending_ = false;
    std::vector<Hidden> hidden_;
    void queue_scan();
    void scan();
    void disable();
    static void CALLBACK window_shown(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD);
};

} // namespace fw3::guard
