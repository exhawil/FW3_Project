#pragma once
#include "view_geometry.hpp"

namespace imageview {
class GpuView {
    struct State;
    std::unique_ptr<State> state;
    ULONGLONG retryAt = 0;
public:
    GpuView();
    ~GpuView();
    bool ready() const noexcept { return GetTickCount64() >= retryAt; }
    bool paint(HWND output, SIZE size, const std::shared_ptr<Image>& image,
               DrawRegion region, ViewTransform transform, Filter filter, COLORREF background);
    void release_image() noexcept;
    void release() noexcept;
};
}
