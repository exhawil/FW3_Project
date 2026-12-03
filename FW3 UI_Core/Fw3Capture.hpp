#pragma once
#include "Fw3Ui.hpp"

namespace fw3::ui {

// The image plane is measured in source pixels. origin is its top-left in client pixels.
struct CapturePlane {
    RECT viewport;
    SIZE image;
    double originX, originY, scale;
    UINT gridPercentTenths = 50;
};

// Values are tenths of a percent. Zero disables the grid. S_FALSE means cancelled.
[[nodiscard]] HRESULT choose_capture_grid(HWND owner, Theme theme, UINT& percentTenths) noexcept;

class RegionCapture final {
public:
    RegionCapture() = default;
    ~RegionCapture();
    RegionCapture(const RegionCapture&) = delete;
    RegionCapture& operator=(const RegionCapture&) = delete;

    [[nodiscard]] bool begin(HWND owner) noexcept;
    void end() noexcept;
    [[nodiscard]] bool active() const noexcept { return overlay_ != nullptr; }
    void busy(bool value) noexcept { busy_ = value; rendered_ = false; }
    [[nodiscard]] RECT selection() const noexcept;
    [[nodiscard]] bool update(const Context& ui, const CapturePlane& plane) noexcept;

    void press(POINT point, const Context& ui, const CapturePlane& plane) noexcept;
    void move(POINT point, const Context& ui, const CapturePlane& plane) noexcept;
    // True means the user clicked the enabled completion button.
    [[nodiscard]] bool release(POINT point, const Context& ui, const CapturePlane& plane) noexcept;
    void release_pointer() noexcept;
    void reflect_selection(SIZE image, bool horizontal) noexcept;
    [[nodiscard]] bool cursor(POINT point, const Context& ui, const CapturePlane& plane) const noexcept;

private:
    struct Point { double x, y; };
    enum class Pointer { idle, corner, selection, button };
    HWND owner_ = nullptr, overlay_ = nullptr;
    HDC dc_ = nullptr;
    HBITMAP bitmap_ = nullptr;
    HGDIOBJ original_ = nullptr;
    DWORD* pixels_ = nullptr;
    SIZE size_{};
    Point anchor_{}, end_{}, offset_{};
    Pointer pointer_ = Pointer::idle;
    int corner_ = -1;
    bool hot_ = false, rendered_ = false, lastHot_ = false, busy_ = false;
    RECT previousHole_{}, previousButton_{};
    POINT screen_{};
    COLORREF accent_{}, text_{}, disabled_{};
    double gridScale_ = 0, gridX_ = 0, gridY_ = 0;

    [[nodiscard]] RECT project(const CapturePlane& plane) const noexcept;
    [[nodiscard]] static RECT button(const Context& ui, RECT viewport) noexcept;
    [[nodiscard]] int hit_corner(POINT point, const Context& ui, const CapturePlane& plane) const noexcept;
    [[nodiscard]] static Point image_point(POINT point, const CapturePlane& plane) noexcept;
    void free_surface() noexcept;
};
} // namespace fw3::ui
