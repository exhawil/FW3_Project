#pragma once

#include "Fw3Ui.hpp"

namespace fw3::text {

inline constexpr auto scrollSettings = L"FW3 TextView\\View";
inline bool smooth_scroll() { return ui::read_setting(scrollSettings, L"SmoothScroll", 0) != 0; }
inline bool save_smooth_scroll(bool enabled) { return ui::write_setting(scrollSettings, L"SmoothScroll", enabled); }

void append_scroll_choices(HMENU menu, UINT normal, UINT smooth, bool enabled);
void set_source_smooth_scroll(HWND view, bool enabled);

// All distances are pixels. Only one frame notification can be pending.
class WheelScroll {
public:
    static constexpr UINT frame = WM_APP + 0x73B;
    WheelScroll() = default;
    ~WheelScroll();
    WheelScroll(const WheelScroll&) = delete;
    WheelScroll& operator=(const WheelScroll&) = delete;
    void cancel();
    int start(HWND view, int distance, int offset = 0);
    int advance(WPARAM generation);
private:
    static void CALLBACK ready(PTP_CALLBACK_INSTANCE, void*, PTP_WAIT, TP_WAIT_RESULT);
    bool schedule(double now);
    HANDLE timer_{};
    PTP_WAIT wait_{};
    HWND view_{};
    WPARAM generation_{};
    double start_{}, lastFrame_{}, next_{}, interval_{};
    HMONITOR monitor_{};
    int total_{}, applied_{};
};

} // namespace fw3::text
