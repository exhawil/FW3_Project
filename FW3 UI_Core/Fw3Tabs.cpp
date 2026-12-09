#include "Fw3Tabs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cwchar>
#include <numbers>
#include <uxtheme.h>
#include <windowsx.h>

namespace fw3::ui {
namespace {
constexpr int tabWidth = 156;
constexpr int tabCorner = 12;
constexpr int closeInset = 10;
constexpr UINT_PTR tabSubclass = 1;

std::array<POINT, 5> tab_outline(RECT face, int cut) {
    return {{{face.left, face.top}, {face.right - cut, face.top},
             {face.right, face.top + cut}, {face.right, face.bottom}, {face.left, face.bottom}}};
}
}

bool Tabs::create(HWND owner, HINSTANCE instance, UINT id, const Context& ui, TabKind kind) noexcept {
    ui_ = &ui;
    kind_ = kind;
    const DWORD sectionStyle = kind_ == TabKind::sections ? TCS_MULTILINE | TCS_RAGGEDRIGHT : 0;
    window_ = CreateWindowExW(0, WC_TABCONTROLW, kind_ == TabKind::sections ? L"작업 탭" : L"문서 탭",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS | WS_CLIPCHILDREN | TCS_FIXEDWIDTH | TCS_BUTTONS | sectionStyle,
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
    const int height=kind_==TabKind::sections?tab_strip_height:tab_strip_height-space::xs;
    TabCtrl_SetItemSize(window_, ui_->px(kind_ == TabKind::sections ? 132 : tabWidth),ui_->px(height));
    InvalidateRect(window_, nullptr, TRUE);
}

bool Tabs::insert(int index, const wchar_t* title, ToolIcon icon) noexcept {
    TCITEMW item{};
    item.mask = TCIF_TEXT;
    if(kind_==TabKind::sections){
        item.mask|=TCIF_PARAM;
        item.lParam=static_cast<LPARAM>(icon);
    }
    item.pszText = const_cast<wchar_t*>(title);
    const bool inserted = TabCtrl_InsertItem(window_, index, &item) >= 0;
    if (inserted) InvalidateRect(window_, nullptr, FALSE);
    return inserted;
}

void Tabs::update(int index, const wchar_t* title, TabStatus status) noexcept {
    TCITEMW item{};
    item.mask = TCIF_TEXT | (kind_==TabKind::documents?TCIF_PARAM:0);
    item.lParam = static_cast<LPARAM>(status);
    item.pszText = const_cast<wchar_t*>(title);
    TabCtrl_SetItem(window_, index, &item);
    RECT bounds{};
    if (tab_rect(index, bounds)) InvalidateRect(window_, &bounds, FALSE);
}

void Tabs::erase(int index) noexcept {
    const bool captured = pressedClose_ >= 0 && GetCapture() == window_;
    hoverTab_ = hoverClose_ = pressedClose_ = -1;
    if (captured) ReleaseCapture();
    TabCtrl_DeleteItem(window_, index);
    InvalidateRect(window_, nullptr, FALSE);
}

void Tabs::select(int index) noexcept {
    if (selected() != index) TabCtrl_SetCurSel(window_, index);
}

int Tabs::selected() const noexcept {
    return TabCtrl_GetCurSel(window_);
}

int Tabs::height() const noexcept {
    int height = ui_->px(tab_strip_height);
    for (int index = 0, count = TabCtrl_GetItemCount(window_); index < count; ++index) {
        RECT bounds{};
        if (tab_rect(index, bounds)) height = std::max(height, int(bounds.bottom) + ui_->px(space::xs));
    }
    return height;
}

bool Tabs::tab_rect(int index, RECT& bounds) const noexcept {
    if (!TabCtrl_GetItemRect(window_, index, &bounds)) return false;
    if (kind_ == TabKind::documents) {
        bounds.top = ui_->px(space::xs / 2);
        bounds.bottom = bounds.top + ui_->px(tab_strip_height - space::xs);
    }
    return true;
}

RECT Tabs::close_rect(RECT tab) const noexcept {
    const int extent = ui_->px(20);
    const LONG top = tab.top + (tab.bottom - tab.top - extent) / 2;
    const LONG right = tab.right - ui_->px(closeInset);
    return {right - extent, top, right, top + extent};
}

void Tabs::paint(HDC dc) const noexcept {
    RECT client{}, clip{};
    GetClientRect(window_, &client);
    if (GetClipBox(dc, &clip) == NULLREGION) return;
    fill(dc, client, ui_->colors().canvas);
    const int active = selected(), count = TabCtrl_GetItemCount(window_);
    const bool enabled = IsWindowEnabled(window_) != FALSE;
    const int focused = enabled && GetFocus() == window_ && !(SendMessageW(window_,WM_QUERYUISTATE,0,0) & UISF_HIDEFOCUS)
        ? TabCtrl_GetCurFocus(window_) : -1;
    for (int index = 0; index < count; ++index) {
        RECT bounds{};
        if (!tab_rect(index, bounds)) continue;
        RECT visible{};
        if (IntersectRect(&visible, &bounds, &clip))
            paint_tab(dc,index,bounds,index == active,index == focused,enabled);
    }
}

void Tabs::paint_tab(HDC dc, int index, RECT bounds, bool active, bool focused, bool enabled) const noexcept {
    const auto& c = ui_->colors();
    const bool contrast = ui_->high_contrast();
    const bool over = enabled && index == hoverTab_;
    const bool section = kind_==TabKind::sections;
    const auto background = active && enabled ? (contrast ? c.accent : c.pressed) : over ? c.hover :
        section ? c.surface : c.subtle;
    const auto foreground = !enabled ? c.disabledText : active && contrast ? c.onAccent : active || over ? c.text : c.muted;
    const int cut=ui_->px(tabCorner);
    auto face=bounds;
    if(section) face.bottom-=ui_->px(metrics::activeBarGap)+ui_->px(metrics::activeBarHeight);
    const auto shape = tab_outline(face, cut);
    const auto previousPen=SelectObject(dc,GetStockObject(NULL_PEN));
    const auto previousBrush=SelectObject(dc,GetStockObject(DC_BRUSH));
    const auto previousColor=SetDCBrushColor(dc,background);
    if (section) {
        if (active) {
            SetDCBrushColor(dc, contrast ? c.focus : c.accent);
            const POINT marker[]{shape[1], {face.right, face.top}, shape[2]};
            Polygon(dc, marker, static_cast<int>(std::size(marker)));
        }
        SetDCBrushColor(dc, focused ? c.focus : active ? c.accent : c.border);
        Polygon(dc, shape.data(), static_cast<int>(shape.size()));
        auto inner = face;
        const auto thickness = ui_->px(focused ? 2 : 1);
        InflateRect(&inner, -thickness, -thickness);
        if (!IsRectEmpty(&inner)) {
            // Inset the bevel by the same perpendicular distance as the straight edges.
            const auto insetCut = static_cast<int>(std::lround((2.0 - std::numbers::sqrt2) * thickness));
            const auto interior = tab_outline(inner, std::max(0, cut - insetCut));
            SetDCBrushColor(dc, background);
            Polygon(dc, interior.data(), static_cast<int>(interior.size()));
        }
    } else {
        Polygon(dc, shape.data(), static_cast<int>(shape.size()));
    }
    if(active && section) {
        fill(dc,{bounds.left,bounds.bottom-ui_->px(metrics::activeBarHeight),bounds.right,bounds.bottom},
             enabled?c.accent:c.disabledText);
    } else if (active && (!contrast || !enabled)) {
        const int inset = ui_->px(space::xs);
        fill(dc,{bounds.left+inset,bounds.bottom-ui_->px(2),bounds.right-inset,bounds.bottom},
             enabled ? c.accent : c.disabledText);
    }
    TCITEMW text{};
    text.mask = TCIF_TEXT | TCIF_PARAM;
    wchar_t caption[1024]{};
    text.pszText = caption;
    text.cchTextMax = static_cast<int>(std::size(caption));
    TabCtrl_GetItem(window_, index, &text);
    const auto status = kind_==TabKind::documents ? static_cast<TabStatus>(text.lParam) : TabStatus::none;
    if (status == TabStatus::modified || status == TabStatus::saved) {
        const bool modified = status == TabStatus::modified;
        const auto color = !enabled ? c.disabledText : contrast ? (modified ? c.text : c.accent)
                                                               : (modified ? c.error : c.positive);
        const POINT corner[]{shape[1],{bounds.right,bounds.top},shape[2]};
        SetDCBrushColor(dc,color);
        Polygon(dc,corner,static_cast<int>(std::size(corner)));
    }
    SetDCBrushColor(dc,previousColor);
    SelectObject(dc,previousBrush);
    SelectObject(dc,previousPen);
    const bool closable = kind_ == TabKind::documents && active;
    const auto close = close_rect(bounds);
    auto label = face;
    label.left += ui_->px(space::sm);
    label.right = closable ? close.left-ui_->px(space::xs) : bounds.right-ui_->px(space::md);
    if(kind_==TabKind::sections && static_cast<ToolIcon>(text.lParam)!=ToolIcon::none){
        const int size=ui_->px(metrics::commandIcon);
        draw_tool_icon(dc,*ui_,static_cast<ToolIcon>(text.lParam),
                       {label.left, (face.top+face.bottom-size)/2},foreground);
        label.left+=size+ui_->px(space::xs);
    }
    ui_->text(dc, label, caption, active ? Type::strong : Type::body, foreground,
        DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX |
        (std::wcschr(caption, L'\\') ? DT_PATH_ELLIPSIS : DT_END_ELLIPSIS));
    if (focused && !section) {
        auto focus = label;
        InflateRect(&focus,ui_->px(2),-ui_->px(2));
        DrawFocusRect(dc,&focus);
    }
    if (!closable) return;

    const bool hot = enabled && index == hoverClose_;
    const bool pressed = hot && index == pressedClose_;
    const auto closeColor = !enabled ? c.disabledText : contrast ? c.onAccent
        : pressed ? c.accentPressed : hot ? c.text : c.muted;
    const int size = ui_->px(metrics::commandIcon);
    draw_tool_icon(dc,*ui_,ToolIcon::close,
        {close.left+(close.right-close.left-size)/2,close.top+(close.bottom-close.top-size)/2},closeColor);
}

int Tabs::hit_close(POINT point) const noexcept {
    if (kind_ != TabKind::documents || !IsWindowEnabled(window_)) return -1;
    const auto index = selected();
    RECT bounds{};
    if (index < 0 || !tab_rect(index, bounds) || !PtInRect(&bounds, point)) return -1;
    const auto close = close_rect(bounds);
    return PtInRect(&close,point) ? index : -1;
}

void Tabs::set_tab_hover(int index) noexcept {
    if (hoverTab_ == index) return;
    const bool entering = hoverTab_ < 0 && index >= 0;
    for (const auto item : {hoverTab_,index}) {
        RECT bounds{};
        if (item >= 0 && item != selected() && tab_rect(item,bounds)) InvalidateRect(window_,&bounds,FALSE);
    }
    hoverTab_ = index;
    if (entering) {
        TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,window_,0};
        TrackMouseEvent(&event);
    }
}

void Tabs::invalidate_close(int index) const noexcept {
    RECT bounds{};
    if (index < 0 || !tab_rect(index,bounds)) return;
    const auto close = close_rect(bounds);
    InvalidateRect(window_,&close,FALSE);
}

void Tabs::set_close_hover(int index) noexcept {
    if (hoverClose_ == index) return;
    invalidate_close(hoverClose_);
    hoverClose_ = index;
    invalidate_close(hoverClose_);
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
        TCHITTESTINFO hit{{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)},0};
        const int close = tabs.hit_close(hit.pt);
        tabs.set_tab_hover(close >= 0 ? close : TabCtrl_HitTest(hwnd,&hit));
        tabs.set_close_hover(close);
        break;
    }
    case WM_MOUSELEAVE:
        tabs.set_tab_hover(-1);
        tabs.set_close_hover(-1);
        break;
    case WM_ENABLE:
        if (!wp) {
            tabs.set_tab_hover(-1);
            tabs.set_close_hover(-1);
            if (tabs.pressedClose_ >= 0 && GetCapture() == hwnd) ReleaseCapture();
        }
        break;
    case WM_LBUTTONDOWN:
        tabs.pressedClose_ = tabs.hit_close({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        if (tabs.pressedClose_ >= 0) {
            SetCapture(hwnd);
            if (GetCapture() != hwnd) tabs.pressedClose_ = -1;
            else {
                tabs.set_tab_hover(tabs.pressedClose_);
                tabs.set_close_hover(tabs.pressedClose_);
                tabs.invalidate_close(tabs.pressedClose_);
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (tabs.pressedClose_ >= 0) {
            const auto pressed = tabs.pressedClose_;
            tabs.pressedClose_ = -1;
            if (GetCapture() == hwnd) ReleaseCapture();
            tabs.invalidate_close(pressed);
            if (pressed == tabs.hit_close({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)})) tabs.request_close(pressed);
            return 0;
        }
        break;
    case WM_CANCELMODE:
        if (tabs.pressedClose_ >= 0 && GetCapture() == hwnd) ReleaseCapture();
        break;
    case WM_CAPTURECHANGED:
        tabs.invalidate_close(tabs.pressedClose_);
        tabs.pressedClose_ = -1;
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
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_UPDATEUISTATE: case WM_SIZE: case WM_ENABLE:
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    }
    return result;
}

} // namespace fw3::ui
