#pragma once

#include "Fw3Ui.hpp"
#include <algorithm>

namespace fw3::ui::detail {

inline RECT active_bar(const Context& ui, RECT bounds) noexcept {
    bounds.top = std::max(bounds.top, bounds.bottom - ui.px(metrics::activeBarHeight));
    return bounds;
}

inline RECT tab_face(const Context& ui, RECT bounds) noexcept {
    bounds.bottom = std::max(bounds.top, active_bar(ui,bounds).top - ui.px(metrics::activeBarGap));
    return bounds;
}

// Return the actual stroke color for adjoining edges at fractional scales.
COLORREF rounded_face(HDC dc, RECT area, const Context& ui, COLORREF face, COLORREF edge,
                      int radius, int stroke) noexcept;

class PaintBuffer {
    HDC dc{};
    HBITMAP bitmap{};
    SIZE size{};
    bool painting = false;

public:
    PaintBuffer() = default;
    PaintBuffer(const PaintBuffer&) = delete;
    PaintBuffer& operator=(const PaintBuffer&) = delete;

    ~PaintBuffer() {
        if (dc) DeleteDC(dc);
        if (bitmap) DeleteObject(bitmap);
    }

    // Only opaque painters may use this path. Keep all coordinates in client space.
    template<class Painter>
    void draw(HDC target, const RECT& dirty, Painter paint) noexcept {
        if (IsRectEmpty(&dirty)) return;
        const LONG w = dirty.right - dirty.left, h = dirty.bottom - dirty.top;
        POINT origin{};
        if (prepare(target,{(w + 31) & ~31L,(h + 31) & ~31L}) &&
            SetViewportOrgEx(dc,-dirty.left,-dirty.top,&origin)) {
            painting = true;
            paint(dc);
            const bool copied = BitBlt(target,dirty.left,dirty.top,w,h,dc,dirty.left,dirty.top,SRCCOPY) != FALSE;
            SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
            painting = false;
            if (copied) return;
        }
        paint(target);
    }

private:
    bool prepare(HDC target, SIZE requested) noexcept {
        // Very large or nested paints use the window DC and leave this buffer intact.
        if (painting || requested.cx > 4096 || requested.cy > 4096 ||
            requested.cx * requested.cy > 1024 * 256) return false;
        if (requested.cx <= size.cx && requested.cy <= size.cy) return true;
        if (!dc) dc = CreateCompatibleDC(target);
        if (!dc) return false;
        const SIZE next{std::max(size.cx, requested.cx), std::max(size.cy, requested.cy)};
        if (next.cx * next.cy > 1024 * 256) return false;
        const auto replacement = CreateCompatibleBitmap(target, next.cx, next.cy);
        if (!replacement) return false;
        const auto previous = SelectObject(dc, replacement);
        if (!previous || previous == HGDI_ERROR) {
            DeleteObject(replacement);
            return false;
        }
        if (bitmap) DeleteObject(bitmap);
        bitmap = replacement;
        size = next;
        return true;
    }
};

} // namespace fw3::ui::detail
