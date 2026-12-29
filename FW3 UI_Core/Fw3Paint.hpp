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
    static constexpr LONG budget = 256 * 1024; // pixels across both retained bitmaps
    struct Surface {
        HBITMAP bitmap{};
        SIZE size{};
        bool fits(SIZE area) const noexcept { return size.cx >= area.cx && size.cy >= area.cy; }
        void clear() noexcept {
            if (bitmap) DeleteObject(bitmap);
            *this = {};
        }
    };
    HDC dc{};
    Surface current{}, spare{};
    bool painting = false;

public:
    PaintBuffer() = default;
    PaintBuffer(const PaintBuffer&) = delete;
    PaintBuffer& operator=(const PaintBuffer&) = delete;

    ~PaintBuffer() {
        if (dc) DeleteDC(dc);
        current.clear();
        spare.clear();
    }

    // Only opaque painters may use this path. Keep all coordinates in client space.
    template<class Painter>
    void draw(HDC target, const RECT& dirty, Painter paint) noexcept {
        if (IsRectEmpty(&dirty)) return;
        const auto width = static_cast<LONGLONG>(dirty.right) - dirty.left;
        const auto height = static_cast<LONGLONG>(dirty.bottom) - dirty.top;
        if (painting || width > 32767 || height > 32767 || width * height > 4 * 1024 * 1024 ||
            dirty.left == LONG_MIN || dirty.top == LONG_MIN) {
            paint(target);
            return;
        }
        const SIZE area{static_cast<LONG>(width),static_cast<LONG>(height)};
        if (pixels(area) > budget) {
            // Large panels need buffering too, but must not displace the hot control surfaces.
            PaintBuffer temporary;
            painting = true;
            const bool copied = temporary.replace(target,area) && temporary.render(target,dirty,area,paint);
            painting = false;
            if (copied) return;
        } else if (prepare(target,area) && render(target,dirty,area,paint)) return;
        paint(target);
    }

private:
    static LONG pixels(SIZE area) noexcept { return area.cx * area.cy; }

    template<class Painter>
    bool render(HDC target, const RECT& dirty, SIZE area, Painter& paint) noexcept {
        POINT origin{};
        if (!SetViewportOrgEx(dc,-dirty.left,-dirty.top,&origin)) return false;
        painting = true;
        paint(dc);
        const bool copied = BitBlt(target,dirty.left,dirty.top,area.cx,area.cy,dc,
                                   dirty.left,dirty.top,SRCCOPY) != FALSE;
        SetViewportOrgEx(dc,origin.x,origin.y,nullptr);
        painting = false;
        return copied;
    }

    bool prepare(HDC target, SIZE area) noexcept {
        if (current.fits(area)) return true;
        if (spare.fits(area)) {
            const auto old = SelectObject(dc,spare.bitmap);
            if (!old || old == HGDI_ERROR) return false;
            std::swap(current,spare);
            return true;
        }
        SIZE rounded{(area.cx+31)&~31L,(area.cy+31)&~31L};
        if (pixels(rounded) > budget) rounded = area;
        const SIZE grown{std::max(current.size.cx,rounded.cx),std::max(current.size.cy,rounded.cy)};
        if (pixels(grown) <= budget) return replace(target,grown);
        // A wide strip and a tall pane may fit separately but not as one bounding box.
        return replace(target,rounded,pixels(rounded) + pixels(current.size) <= budget);
    }

    bool replace(HDC target, SIZE next, bool retainCurrent = false) noexcept {
        if (!dc) dc = CreateCompatibleDC(target);
        if (!dc) return false;
        const auto replacement = CreateCompatibleBitmap(target,next.cx,next.cy);
        if (!replacement) return false;
        const auto previous = SelectObject(dc,replacement);
        if (!previous || previous == HGDI_ERROR) {
            DeleteObject(replacement);
            return false;
        }
        if (retainCurrent) {
            spare.clear();
            spare = current;
        } else {
            current.clear();
            if (pixels(next) + pixels(spare.size) > budget) spare.clear();
        }
        current = {replacement,next};
        return true;
    }
};

} // namespace fw3::ui::detail
