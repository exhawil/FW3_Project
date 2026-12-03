#include "toolbar.hpp"

namespace toolbar {
namespace {
namespace ui = fw3::ui;

void paint(HWND button, HDC dc, Glyph glyph, const ui::Context& core) {
    RECT area{};
    GetClientRect(button, &area);
    const auto& c = core.colors();
    const auto state = SendMessageW(button, BM_GETSTATE, 0, 0);
    const bool enabled = IsWindowEnabled(button) != FALSE;
    const bool hot = enabled && GetPropW(button, L"FW3ToolbarHot");
    const bool checked = SendMessageW(button, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const bool inDialog = glyph == Glyph::Switch;
    const bool plain = glyph == Glyph::Plain || glyph == Glyph::Apply;
    const bool primary = glyph == Glyph::Apply && enabled;
    const bool accented = enabled && checked;
    const auto bg = primary ? (state & BST_PUSHED) ? c.accentPressed : hot ? c.accentHover : c.accent :
                    !enabled ? c.surface : (state & BST_PUSHED) ? c.pressed : hot ? c.hover : c.surface;
    const auto fg = primary ? c.onAccent : enabled ? c.text : c.disabledText;
    ui::fill(dc, area, bg);
    if (plain && !primary) ui::frame(dc, area, c.border, core.px(1));
    const int mid = (area.top + area.bottom) / 2;
    const int size = core.px(ui::metrics::commandIcon);
    const int x = core.px(3);
    if (inDialog) {
        const RECT marker{x, mid - size / 2, x + size, mid - size / 2 + size};
        ui::fill(dc, marker, accented ? c.accent : c.surface);
        ui::frame(dc, marker, accented ? c.accent : c.border, core.px(1));
        if (checked) core.text(dc, marker, L"✓", ui::Type::strong, accented ? c.onAccent : fg,
                               DT_SINGLELINE | DT_VCENTER | DT_CENTER);
    }

    wchar_t text[80]{};
    GetWindowTextW(button, text, ARRAYSIZE(text));
    auto caption = area;
    caption.left = plain ? core.px(4) : x + size + core.px(6);
    caption.right -= core.px(4);
    core.text(dc, caption, text, primary ? ui::Type::strong : ui::Type::body, fg,
              DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | (plain ? DT_CENTER : DT_LEFT));
    if ((state & BST_FOCUS) && !(SendMessageW(button, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        InflateRect(&area, -core.px(2), -core.px(2));
        ui::frame(dc, area, primary ? c.onAccent : c.focus, core.px(1));
    }
}

LRESULT CALLBACK buttonProc(HWND button, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    const auto& core = *reinterpret_cast<const ui::Context*>(ref);
    const auto glyph = static_cast<Glyph>(id - 1);
    switch (msg) {
    case WM_PAINT: {
        PAINTSTRUCT region{};
        auto dc = BeginPaint(button, &region);
        paint(button, dc, glyph, core);
        EndPaint(button, &region);
        return 0;
    }
    case WM_PRINTCLIENT: paint(button, reinterpret_cast<HDC>(wp), glyph, core); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_MOUSEMOVE:
        if (!GetPropW(button, L"FW3ToolbarHot")) {
            TRACKMOUSEEVENT event{sizeof(event), TME_LEAVE, button, 0};
            if (TrackMouseEvent(&event)) SetPropW(button, L"FW3ToolbarHot", reinterpret_cast<HANDLE>(1));
            InvalidateRect(button, nullptr, FALSE);
        }
        break;
    case WM_MOUSELEAVE:
        RemovePropW(button, L"FW3ToolbarHot");
        InvalidateRect(button, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemovePropW(button, L"FW3ToolbarHot");
        RemoveWindowSubclass(button, buttonProc, id);
        break;
    case WM_ENABLE: case WM_SETTEXT: case WM_SETFOCUS: case WM_KILLFOCUS: case BM_SETSTATE: case BM_SETCHECK:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_CAPTURECHANGED: case WM_UPDATEUISTATE:
    case WM_KEYDOWN: case WM_KEYUP: case WM_THEMECHANGED: {
        const auto result = DefSubclassProc(button, msg, wp, lp);
        InvalidateRect(button, nullptr, FALSE);
        return result;
    }
    }
    return DefSubclassProc(button, msg, wp, lp);
}
}

void attach(HWND button, Glyph glyph, const ui::Context& core) {
    SetWindowSubclass(button, buttonProc, static_cast<UINT_PTR>(glyph) + 1, reinterpret_cast<DWORD_PTR>(&core));
}

}
