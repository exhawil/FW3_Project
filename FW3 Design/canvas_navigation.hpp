#pragma once

#include "canvas.hpp"

namespace fw3::design {
class CanvasNavigation {
public:
    static constexpr UINT frameReady = WM_APP + 17;
    enum class PaintResult { fallback, painted, keepPrevious };
    enum class ViewChange { immediate, pan, settledPan, zoom };

    CanvasNavigation();
    ~CanvasNavigation();
    CanvasNavigation(const CanvasNavigation&) = delete;
    CanvasNavigation& operator=(const CanvasNavigation&) = delete;

    void invalidate();
    PaintResult paint_drag(HDC dc, RECT area, RECT clip, const ui::Context& ui, const Document& doc,
                           CanvasResources& resources, Point offset, double zoom, std::span<const int> indices);
    PaintResult paint(HWND window, HDC dc, RECT area, RECT clip, const ui::Context& ui, const Document& doc,
                      CanvasResources& resources, Point offset, double zoom, ViewChange change);
private:
    struct State;
    std::unique_ptr<State> state_;
};
}
