#pragma once

#include <windows.h>
#include <atomic>
#include <thread>

namespace fw3::media {

inline constexpr UINT frame_capture_ready = WM_APP + 14;

class FrameCapture final {
public:
    bool start(HWND owner, HWND video) noexcept;
    void cancel() noexcept { worker_.request_stop(); }

private:
    std::atomic_bool busy_{};
    std::jthread worker_;
};

void open_frames_folder(HWND owner);

}
