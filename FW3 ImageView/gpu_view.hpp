#pragma once
#include "view_geometry.hpp"
#include <thread>

namespace imageview {
class GpuView {
    struct State;
    std::unique_ptr<State> state, staging;
    std::atomic_bool completed{false};
    std::jthread worker;
    ULONGLONG retryAt = 0;
public:
    GpuView();
    ~GpuView();
    bool prepare(HWND owner, UINT notification);
    bool collect();
    bool paint(HWND output, SIZE size, const std::shared_ptr<Image>& image,
               DrawRegion region, ViewTransform transform, Filter filter, COLORREF canvas, COLORREF background);
    void release_image() noexcept;
    void release() noexcept;
};
}
