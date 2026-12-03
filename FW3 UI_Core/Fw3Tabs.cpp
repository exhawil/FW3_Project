#include "Fw3Tabs.hpp"

#include <cwchar>
#include <uxtheme.h>
#include <windowsx.h>

namespace fw3::ui {
namespace {
constexpr int tabWidth = 156;
constexpr int tabCorner = 18;
constexpr int statusGap = 6;
constexpr int closeCornerInset = 5;
constexpr int closeHalfSize = 3;
constexpr UINT_PTR tabSubclass = 1;
}

bool Tabs::create(HWND owner, HINSTANCE instance, UINT id, const Context& ui) noexcept {
    ui_ = &ui;
    window_ = CreateWindowExW(0, WC_TABCONTROLW, L"문서 탭",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | TCS_FIXEDWIDTH | TCS_BUTTONS,
        0, 0, 0, 0, owner, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance, nullptr);
    if (!window_) return false;
    if (!SetWindowSubclass(window_, procedure, tabSubclass, reinterpret_cast<DWORD_PTR>(this))) {
        DestroyWindow(window_);
        window_ = nullptr;
        return false;
    }
    appearance();
    return true;
}

void Tabs::appearance() noexcept {
    if (!window_) return;
    (void)SetWindowTheme(window_, ui_->high_contrast() ? nullptr : L"", nullptr);
    ui_->set_font(window_);
    TabCtrl_SetItemSize(window_, ui_->px(tabWidth), ui_->px(tab_strip_height - space::xs));
    InvalidateRect(window_, nullptr, TRUE);
}

bool Tabs::insert(int index, const wchar_t* title) noexcept {
    TCITEMW item{};
    item.mask = TCIF_TEXT;
    item.pszText = const_cast<wchar_t*>(title);
    const bool inserted = TabCtrl_InsertItem(window_, index, &item) >= 0;
    if (inserted) InvalidateRect(window_, nullptr, FALSE);
    return inserted;
}

void Tabs::update(int index, const wchar_t* title, TabStatus status) noexcept {
    TCITEMW item{};
    item.mask = TCIF_TEXT | TCIF_PARAM;
    item.lParam = static_cast<LPARAM>(status);
    item.pszText = const_cast<wchar_t*>(title);
    TabCtrl_SetItem(window_, index, &item);
    RECT bounds{};
    if (tab_rect(index, bounds)) InvalidateRect(window_, &bounds, FALSE);
}

void Tabs::erase(int index) noexcept {
    hoverClose_ = pressedClose_ = -1;
    TabCtrl_DeleteItem(window_, index);
    InvalidateRect(window_, nullptr, FALSE);
}

void Tabs::select(int index) noexcept {
    if (selected() != index) TabCtrl_SetCurSel(window_, index);
}

int Tabs::selected() const noexcept {
    return TabCtrl_GetCurSel(window_);
}

bool Tabs::tab_rect(int index, RECT& bounds) const noexcept {
    if (!TabCtrl_GetItemRect(window_, index, &bounds)) return false;
    bounds.top = ui_->px(space::xs / 2);
    bounds.bottom = bounds.top + ui_->px(tab_strip_height - space::xs);
    return true;
}

RECT Tabs::close_rect(RECT tab) const noexcept {
    const int extent = ui_->px(metrics::compactToolbarControl);
    const LONG top = tab.top + (tab.bottom - tab.top - extent) / 2;
    const LONG right = tab.right - ui_->px(space::xs);
    return {right - extent, top, right, top + extent};
}

void Tabs::paint(HDC dc) const noexcept {
    RECT client{}, clip{};
    GetClientRect(window_, &client);
    if (GetClipBox(dc, &clip) == NULLREGION) return;
    fill(dc, client, ui_->colors().canvas);
    const int active = selected(), count = TabCtrl_GetItemCount(window_);
    for (int index = 0; index < count; ++index) {
        RECT bounds{};
        if (!tab_rect(index, bounds)) continue;
        if (bounds.left >= clip.right) break;
        if (bounds.right > clip.left) paint_tab(dc, index, bounds, index == active);
    }
}

void Tabs::paint_tab(HDC dc, int index, RECT bounds, bool active) const noexcept {
    const auto& c = ui_->colors();
    const auto background = active ? c.accent : c.subtle;
    const auto foreground = active ? c.onAccent : c.muted;
    const int cut = ui_->px(tabCorner);
    const POINT shape[]{
        {bounds.left, bounds.top}, {bounds.right - cut, bounds.top},
        {bounds.right, bounds.top + cut}, {bounds.right, bounds.bottom}, {bounds.left, bounds.bottom}
    };
    const auto previousPen = SelectObject(dc, GetStockObject(NULL_PEN));
    const auto previousBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    const auto previousColor = SetDCBrushColor(dc, background);
    Polygon(dc, shape, static_cast<int>(std::size(shape)));
    TCITEMW text{};
    text.mask = TCIF_TEXT | TCIF_PARAM;
    wchar_t caption[1024]{};
    text.pszText = caption;
    text.cchTextMax = static_cast<int>(std::size(caption));
    TabCtrl_GetItem(window_, index, &text);
    const auto status = static_cast<TabStatus>(text.lParam);
    const bool pressed = active && index == pressedClose_;
    const bool hot = active && (pressed || index == hoverClose_);
    if (status != TabStatus::none || hot) {
        const int markerSize = cut - ui_->px(active ? 1 : statusGap);
        const POINT marker[]{
            {bounds.right - markerSize, bounds.top}, {bounds.right, bounds.top},
            {bounds.right, bounds.top + markerSize}
        };
        const auto markerColor = hot ? (pressed ? c.accentPressed : c.accentHover)
            : (status == TabStatus::modified ? c.error : c.positive);
        SetDCBrushColor(dc, markerColor);
        Polygon(dc, marker, static_cast<int>(std::size(marker)));
    }
    SetDCBrushColor(dc, previousColor);
    SelectObject(dc, previousBrush);
    SelectObject(dc, previousPen);

    auto label = bounds;
    label.left += ui_->px(space::sm);
    label.right -= ui_->px(space::md);
    const auto close = close_rect(bounds);
    if (active) label.right = close.left;
    ui_->text(dc, label, caption, active ? Type::strong : Type::body, foreground,
        DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX |
        (std::wcschr(caption, L'\\') ? DT_PATH_ELLIPSIS : DT_END_ELLIPSIS));
    if (!active) return;

    const auto closeColor = hot ? c.onAccent : status == TabStatus::none ? c.text :
        ui_->high_contrast() ? c.canvas : c.onAccent;
    if (const auto pen = CreatePen(PS_SOLID, ui_->px(1), closeColor)) {
        const int inset = ui_->px(closeCornerInset), half = ui_->px(closeHalfSize);
        const LONG x = bounds.right - inset, y = bounds.top + inset;
        const POINT down[]{{x - half, y - half}, {x + half, y + half}};
        const POINT up[]{{x - half, y + half}, {x + half, y - half}};
        const auto oldPen = SelectObject(dc, pen);
        Polyline(dc, down, ARRAYSIZE(down));
        Polyline(dc, up, ARRAYSIZE(up));
        SelectObject(dc, oldPen);
        DeleteObject(pen);
    }
    if (GetFocus() == window_ && !(SendMessageW(window_, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        auto focus = label;
        InflateRect(&focus, ui_->px(2), -ui_->px(2));
        DrawFocusRect(dc, &focus);
    }
}

int Tabs::hit_close(POINT point) const noexcept {
    const auto index = selected();
    RECT bounds{};
    if (index < 0 || !tab_rect(index, bounds) || !PtInRect(&bounds, point)) return -1;
    const auto close = close_rect(bounds);
    const auto cut = ui_->px(tabCorner);
    const bool inCorner = point.x - (bounds.right - cut) > point.y - bounds.top;
    return (inCorner || PtInRect(&close, point)) ? index : -1;
}

void Tabs::request_close(int index) const noexcept {
    auto owner = GetParent(window_);
    TabCloseNotification notice{{window_, static_cast<UINT_PTR>(GetDlgCtrlID(window_)), tab_close_requested}, index};
    SendMessageW(owner, WM_NOTIFY, notice.header.idFrom, reinterpret_cast<LPARAM>(&notice));
}

LRESULT CALLBACK Tabs::procedure(HWND hwnd, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR reference) noexcept {
    auto& tabs = *reinterpret_cast<Tabs*>(reference);
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        tabs.paint(dc);
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        tabs.paint(reinterpret_cast<HDC>(wp));
        return 0;
    case WM_MOUSEMOVE: {
        const int hit = tabs.hit_close({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        if (hit != tabs.hoverClose_) {
            tabs.hoverClose_ = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        TRACKMOUSEEVENT time{sizeof(time), TME_LEAVE, hwnd, 0};
        TrackMouseEvent(&time);
        break;
    }
    case WM_MOUSELEAVE:
        tabs.hoverClose_ = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_LBUTTONDOWN:
        tabs.pressedClose_ = tabs.hit_close({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        if (tabs.pressedClose_ >= 0) {
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (tabs.pressedClose_ >= 0) {
            const auto pressed = tabs.pressedClose_;
            tabs.pressedClose_ = -1;
            ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            if (pressed == tabs.hit_close({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})) tabs.request_close(pressed);
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        tabs.pressedClose_ = -1;
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, procedure, id);
        tabs.window_ = nullptr;
        break;
    }
    const auto result = DefSubclassProc(hwnd, message, wp, lp);
    switch (message) {
    case TCM_SETCURSEL: case TCM_SETCURFOCUS:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_KEYDOWN: case WM_HSCROLL:
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_UPDATEUISTATE: case WM_SIZE:
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    }
    return result;
}

} // namespace fw3::ui
