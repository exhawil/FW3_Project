// Size tuning stays inside the statically linked UI translation unit.
#if defined(_MSC_VER) && !defined(_DEBUG)
#pragma optimize("s", on)
#endif

#include "Fw3Tabs.hpp"
#include "Fw3Paint.hpp"

#include <algorithm>
#include <cwchar>
#include <uxtheme.h>
#include <windowsx.h>

namespace fw3::ui {
namespace {
constexpr int tabWidth = 156;
constexpr int closeInset = 10;
constexpr UINT_PTR tabSubclass = 1;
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
    bar_ = {};
    barIndex_ = -1;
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

void Tabs::reset_pointer() noexcept {
    const bool captured = pressedClose_ >= 0 && GetCapture() == window_;
    hoverTab_ = hoverClose_ = pressedClose_ = -1;
    if (captured) ReleaseCapture();
}

void Tabs::erase(int index) noexcept {
    TabCtrl_DeleteItem(window_, index);
    InvalidateRect(window_, nullptr, FALSE);
}

void Tabs::select(int index) noexcept {
    if (selected() != index) TabCtrl_SetCurSel(window_, index);
}

int Tabs::selected() const noexcept {
    return TabCtrl_GetCurSel(window_);
}

int Tabs::face_height() const noexcept {
    RECT bounds{};
    if (!window_ || !tab_rect(0,bounds)) return 0;
    const auto face = detail::tab_face(*ui_,bounds);
    return face.bottom - face.top;
}

int Tabs::height() const noexcept {
    int height = ui_->px(tab_strip_height);
    // Document tabs occupy a single fixed-height row, even when scrolled.
    if (kind_ == TabKind::documents) return height;
    const int count = TabCtrl_GetItemCount(window_);
    for (int index = 0; index < count; ++index) {
        RECT bounds{};
        if (tab_rect(index, bounds)) height = std::max(height, int(bounds.bottom) + ui_->px(space::xs));
    }
    return height;
}

bool Tabs::tab_rect(int index, RECT& bounds) const noexcept {
    if (!TabCtrl_GetItemRect(window_, index, &bounds)) return false;
    if (kind_ == TabKind::documents) {
        bounds.top = ui_->px(space::xs / 2);
        bounds.bottom = ui_->px(tab_strip_height);
    }
    return true;
}

RECT Tabs::close_rect(RECT tab) const noexcept {
    tab = detail::tab_face(*ui_,tab);
    const int extent = ui_->px(20);
    const LONG top = tab.top + (tab.bottom - tab.top - extent) / 2;
    const LONG right = tab.right - ui_->px(closeInset);
    return {right - extent, top, right, top + extent};
}

// Resolve the final selection after the owner has handled TCN_SELCHANGE.
void Tabs::sync_bar() noexcept {
    const int index = selected();
    RECT bounds{};
    if (index < 0 || !tab_rect(index,bounds)) {
        barIndex_ = -1;
        bar_ = {};
        return;
    }
    const auto dest = detail::active_bar(*ui_,bounds);
    if (index == barIndex_ && EqualRect(&dest,&bar_.to)) return;
    const int previous = barIndex_;
    barIndex_ = index;
    // A scroll, wrap or DPI change invalidates the old coordinate space.
    if (previous >= 0 && previous != index && dest.top == bar_.to.top &&
        tab_rect(previous,bounds) && bounds.left == bar_.to.left &&
        IsWindowVisible(window_) && !ui_->high_contrast() && detail::BarSlide::enabled()) {
        bar_.start(window_,bar_.current,dest);
    } else {
        bar_.frameToken = 0;
        bar_.current = bar_.to = dest;
    }
}

void Tabs::paint(HDC dc, const RECT& dirty) const noexcept {
    RECT client{}, clip{};
    GetClientRect(window_, &client);
    // The reusable bitmap can be much larger than this update.
    if (!IntersectRect(&clip, &client, &dirty)) return;
    fill(dc, clip, ui_->colors().*background_);
    const int active = selected(), count = TabCtrl_GetItemCount(window_);
    const bool enabled = IsWindowEnabled(window_) != FALSE;
    const int focused = enabled && GetFocus() == window_ && !(SendMessageW(window_,WM_QUERYUISTATE,0,0) & UISF_HIDEFOCUS)
        ? TabCtrl_GetCurFocus(window_) : -1;
    for (int index = 0; index < count; ++index) {
        RECT bounds{};
        if (!tab_rect(index, bounds)) continue;
        if (kind_ == TabKind::documents && bounds.left >= clip.right &&
            !(GetWindowLongPtrW(window_, GWL_EXSTYLE) & WS_EX_LAYOUTRTL)) break;
        RECT visible{};
        if (IntersectRect(&visible, &bounds, &clip))
            paint_tab(dc,index,bounds,index == active,index == focused,enabled);
    }
    RECT bar{};
    if (active >= 0 && tab_rect(active,bar)) {
        bar = bar_.frameToken && active == barIndex_ ? bar_.current : detail::active_bar(*ui_,bar);
        RECT visible{};
        if (IntersectRect(&visible,&bar,&clip))
            fill(dc,visible,enabled ? ui_->colors().accent : ui_->colors().disabledText);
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
    const auto face = detail::tab_face(*ui_,bounds);
    const auto edge = focused ? c.focus : active && enabled && !contrast ? c.accent :
                      section || over ? c.line : background;
    const int radius = ui_->px(metrics::controlCorner + 1);
    const int stroke = ui_->px(focused ? 2 : 1);
    const auto outline = detail::rounded_face(dc,face,*ui_,background,edge,radius,stroke);
    if (!section && !contrast) {
        // The document status flag shares a square corner with the top and right edges.
        fill(dc,{face.right-radius,face.top,face.right,face.top+radius},outline);
        if (outline != background)
            fill(dc,{face.right-radius,face.top+stroke,face.right-stroke,face.top+radius},background);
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
        const auto color = !enabled ? c.disabledText : contrast ? foreground
                                                               : (modified ? c.error : c.positive);
        const int side = ui_->px(7);
        const LONG right = bounds.right - stroke, top = bounds.top + stroke;
        const auto diagonal = ((color & 0xfefefe) >> 1) + ((background & 0xfefefe) >> 1);
        for (int row = 0; row < side; ++row) {
            const LONG left = right-side+row;
            fill(dc,{left,top+row,right,top+row+1},color);
            if (!contrast) fill(dc,{left,top+row,left+1,top+row+1},diagonal);
        }
        if (contrast && !modified)
            for (int row = 0; row < side-3; ++row)
                fill(dc,{right-side+row+2,top+row+1,right-1,top+row+2},background);
    }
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
        : pressed ? c.accentPressed : hot ? c.error : c.muted;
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
    if (message >= 0xc000 && message == detail::BarSlide::message()) {
        auto& bar = tabs.bar_;
        if (wp && wp == bar.frameToken) {
            const auto old = bar.current;
            bar.advance(hwnd,lp);
            if (!EqualRect(&old,&bar.current)) {
                RECT dirty{};
                UnionRect(&dirty,&old,&bar.current);
                InvalidateRect(hwnd,&dirty,FALSE);
            }
        }
        return 0;
    }
    switch (message) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        tabs.sync_bar();
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        thread_local detail::PaintBuffer buffer;
        buffer.draw(dc,paint.rcPaint,[&](HDC target) { tabs.paint(target,paint.rcPaint); });
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_PRINTCLIENT: {
        RECT clip{};
        const auto dc = reinterpret_cast<HDC>(wp);
        if (GetClipBox(dc,&clip) > NULLREGION) tabs.paint(dc,clip);
        return 0;
    }
    case TCM_INSERTITEMW: case TCM_INSERTITEMA: case TCM_DELETEITEM: case TCM_DELETEALLITEMS:
    case WM_HSCROLL: case WM_SIZE: case WM_THEMECHANGED: case WM_SHOWWINDOW:
        tabs.bar_ = {};
        tabs.barIndex_ = -1;
        [[fallthrough]];
    case TCM_SETCURSEL: case TCM_SETCURFOCUS:
        tabs.reset_pointer();
        break;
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
    case WM_CAPTURECHANGED:
        if (tabs.pressedClose_ >= 0) {
            tabs.set_tab_hover(-1);
            tabs.invalidate_close(tabs.pressedClose_);
            tabs.reset_pointer();
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, procedure, id);
        tabs.reset_pointer();
        tabs.bar_ = {};
        tabs.barIndex_ = -1;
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
