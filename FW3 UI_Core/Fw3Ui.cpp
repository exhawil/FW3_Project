// Size tuning stays inside the statically linked UI translation unit.
#if defined(_MSC_VER) && !defined(_DEBUG)
#pragma optimize("s", on)
#endif

#include "Fw3Ui.hpp"
#include "Fw3Paint.hpp"
#include "Fw3Data.hpp"
#include "Fw3Ipc.inl"

#include <dwmapi.h>
#include <richedit.h>
#include <uxtheme.h>
#include <windowsx.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <limits>
#include <list>
#include <memory>
#include <new>
#include <numeric>
#include <string>
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "comctl32.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "uxtheme.lib")
#pragma comment(lib, "msimg32.lib")
#pragma comment(linker, "\"/manifestdependency:type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")

namespace fw3::ui {
bool copy_text(HWND owner, std::wstring_view text) noexcept {
    const auto memory = GlobalAlloc(GMEM_MOVEABLE, (text.size() + 1) * sizeof(wchar_t));
    if (!memory) return false;
    auto* destination = static_cast<wchar_t*>(GlobalLock(memory));
    if (!destination) { GlobalFree(memory); return false; }
    if (!text.empty()) std::memcpy(destination, text.data(), text.size() * sizeof(wchar_t));
    destination[text.size()] = L'\0';
    GlobalUnlock(memory);
    bool copied = false;
    if (OpenClipboard(owner)) {
        copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
        CloseClipboard();
    }
    if (!copied) GlobalFree(memory);
    return copied;
}

bool confirm_recycle(HWND owner, const wchar_t* name) {
    const auto text = std::wstring(L"이 파일을 휴지통으로 이동할까요?\n\n") + name;
    return MessageBoxW(owner, text.c_str(), L"삭제 확인", MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) == IDYES;
}
namespace {

constexpr COLORREF hex(unsigned rgb) noexcept {
    return RGB((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
}

constexpr Palette light{
    hex(0xFFFFFF), hex(0xFFFFFF), hex(0xF8FAFD), hex(0x102236), hex(0x40566F),
    hex(0xB8C7D9), hex(0x637892), hex(0x204CC4), hex(0x193FAF), hex(0x143489),
    hex(0xFFFFFF), hex(0x204CC4), hex(0xDFEBFC), hex(0xC9DDFB), hex(0x586A80),
    hex(0x1A664E), hex(0xAE2D40), hex(0xECF0F7)
};

constexpr Palette dark{
    hex(0x101721), hex(0x192331), hex(0x202D3D), hex(0xF2F7FF), hex(0xBACBDD),
    hex(0x3B4D61), hex(0x869DB5), hex(0x92D4FF), hex(0xB5E4FF), hex(0x78BFEF),
    hex(0x0C2941), hex(0x9EDBFF), hex(0x2B4056), hex(0x304F6B), hex(0xA0B2C6),
    hex(0x8EDDCA), hex(0xFFACB8), hex(0x171F2D)
};

Palette contrast_palette() noexcept {
    const auto window = GetSysColor(COLOR_WINDOW);
    const auto text = GetSysColor(COLOR_WINDOWTEXT);
    const auto highlight = GetSysColor(COLOR_HIGHLIGHT);
    const auto highlightText = GetSysColor(COLOR_HIGHLIGHTTEXT);
    return {window, window, GetSysColor(COLOR_BTNFACE), text, text, text, text,
            highlight, highlight, highlight, highlightText, text,
            window, window, GetSysColor(COLOR_GRAYTEXT), text, text, GetSysColor(COLOR_BTNFACE)};
}

constexpr UINT_PTR subclassId = 1;
constexpr LONG_PTR nativeClientEdges = WS_EX_CLIENTEDGE | WS_EX_STATICEDGE;

bool has_native_control_edge(HWND control) noexcept {
    return (GetWindowLongPtrW(control,GWL_STYLE) & WS_BORDER) ||
        (GetWindowLongPtrW(control,GWL_EXSTYLE) & nativeClientEdges);
}

void clear_native_control_edge(HWND control) noexcept {
    const auto style = GetWindowLongPtrW(control,GWL_STYLE);
    const auto extended = GetWindowLongPtrW(control,GWL_EXSTYLE);
    if (style & WS_BORDER) SetWindowLongPtrW(control,GWL_STYLE,style & ~static_cast<LONG_PTR>(WS_BORDER));
    if (extended & nativeClientEdges) SetWindowLongPtrW(control,GWL_EXSTYLE,extended & ~nativeClientEdges);
}
thread_local HWND paneLayoutOwner{};
constexpr DWORD_PTR primaryFlag = 1;
constexpr DWORD_PTR hoverFlag = 2;
constexpr unsigned buttonIconShift = 2;
constexpr DWORD_PTR buttonToolIconFlag = DWORD_PTR(1) << 16;
constexpr DWORD_PTR buttonIconLeadingFlag = DWORD_PTR(1) << 17;

COLORREF soft_outline(const Context& ui, COLORREF body, COLORREF edge, unsigned strength) noexcept {
    if (ui.high_contrast()) return edge;
    const auto channel = [strength](unsigned base, unsigned target) {
        return (base * (100 - strength) + target * strength + 50) / 100;
    };
    return RGB(channel(GetRValue(body),GetRValue(edge)),channel(GetGValue(body),GetGValue(edge)),
               channel(GetBValue(body),GetBValue(edge)));
}

void fill_rounded(HDC dc, RECT bounds, COLORREF color, int radius) noexcept {
    if (IsRectEmpty(&bounds)) return;
    const LONG diameter = std::min({bounds.right - bounds.left,bounds.bottom - bounds.top,2L * radius});
    if (diameter < 2) {
        fill(dc,bounds,color);
        return;
    }
    const auto pen = SelectObject(dc,GetStockObject(NULL_PEN));
    const auto brush = SelectObject(dc,GetStockObject(DC_BRUSH));
    const auto previous = SetDCBrushColor(dc,color);
    RoundRect(dc,bounds.left,bounds.top,bounds.right,bounds.bottom,diameter,diameter);
    SetDCBrushColor(dc,previous);
    SelectObject(dc,brush);
    SelectObject(dc,pen);
}

void paint_rounded_frame(HDC dc, RECT area, COLORREF face, COLORREF edge, int radius, int stroke) noexcept;

void paint_control_face(HDC dc, RECT bounds, const Context& ui, COLORREF body, COLORREF outline,
                        bool square = false) noexcept {
    const int radius = square || ui.high_contrast() ? 0 : ui.px(metrics::controlCorner);
    detail::rounded_face(dc,bounds,ui,body,outline,radius,ui.px(1));
}

void paint_chevron(HDC dc, const Context& ui, POINT center, COLORREF color, bool up = false) noexcept {
    const int half=std::max(2,ui.px(4)), depth=std::max(1,ui.px(3)), stroke=std::max(1,ui.px(2));
    const LONG baseline=center.y-(depth+stroke)/2;
    const auto brush=static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    const auto previous=SetDCBrushColor(dc,color);
    // Mirror the same pixel columns so GDI cannot round the two slopes differently.
    for(int i=0;i<half;++i) {
        const int rise=MulDiv(i,depth,half-1);
        const LONG y=baseline+(up ? depth-rise : rise);
        const LONG x=half-i;
        const RECT left{center.x-x,y,center.x-x+1,y+stroke};
        const RECT right{center.x+x-1,y,center.x+x,y+stroke};
        FillRect(dc,&left,brush);
        FillRect(dc,&right,brush);
    }
    SetDCBrushColor(dc,previous);
}

constexpr wchar_t dialogHotProperty[] = L"FW3.UI.DialogHot";

bool is_checkbox(LONG_PTR kind) noexcept {
    return kind == BS_CHECKBOX || kind == BS_AUTOCHECKBOX || kind == BS_3STATE || kind == BS_AUTO3STATE;
}

void paint_group(HWND control, HDC dc, const Context& ui) noexcept {
    RECT area{};
    GetClientRect(control, &area);
    wchar_t label[256]{};
    GetWindowTextW(control, label, static_cast<int>(std::size(label)));
    const bool hideMnemonic = (SendMessageW(control, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL) != 0;
    const UINT flags = DT_SINGLELINE | (hideMnemonic ? DT_HIDEPREFIX : 0);
    auto measured = area;
    const auto font = SelectObject(dc,ui.font(Type::strong));
    DrawTextW(dc,label,-1,&measured,flags | DT_CALCRECT);
    SelectObject(dc, font);

    const auto& c = ui.colors();
    const LONG stroke = ui.px(1);
    const LONG titleHeight = *label ? std::min(measured.bottom, area.bottom) : 0;
    const LONG rule = titleHeight / 2;
    const LONG start = std::min<LONG>(ui.px(8), area.right);
    const LONG end = std::min(start + measured.right, std::max(start, area.right - ui.px(5)));
    fill(dc, {0, 0, area.right, titleHeight}, c.surface);
    if (*label) {
        fill(dc,{0,rule,std::max(0L,start-ui.px(3)),rule+stroke},c.line);
        fill(dc,{std::min(area.right,end+ui.px(3)),rule,area.right,rule+stroke},c.line);
        ui.text(dc,{start,0,end,titleHeight},label,Type::strong,
                IsWindowEnabled(control) ? c.text : c.disabledText,flags | DT_VCENTER | DT_END_ELLIPSIS);
    } else fill(dc,{0,rule,area.right,rule+stroke},c.line);
    fill(dc,{0,rule,stroke,area.bottom},c.line);
    fill(dc,{area.right-stroke,rule,area.right,area.bottom},c.line);
    fill(dc,{0,area.bottom-stroke,area.right,area.bottom},c.line);
}

void paint_combo(HWND control, HDC dc, const Context& ui) noexcept {
    RECT area{};
    GetClientRect(control, &area);
    const auto& c = ui.colors();
    const bool enabled = IsWindowEnabled(control) != FALSE;
    const bool open = SendMessageW(control, CB_GETDROPPEDSTATE, 0, 0) != 0;
    const bool focused = GetFocus() == control;
    COMBOBOXINFO info{};
    info.cbSize = sizeof(info);
    if (!GetComboBoxInfo(control, &info)) return;
    auto button = info.rcButton;
    const bool rtl = (GetWindowLongPtrW(control, GWL_EXSTYLE) & WS_EX_LAYOUTRTL) != 0;
    const auto width = std::min(area.right,std::max(button.right-button.left,LONG(ui.px(22))));
    button = rtl ? RECT{0,0,width,area.bottom} : RECT{area.right-width,0,area.right,area.bottom};
    const bool hot = enabled && GetPropW(control,dialogHotProperty);
    const auto text = enabled ? c.text : c.disabledText;
    fill(dc,area,c.surface);
    const auto body = enabled ? c.surface : c.subtle;
    paint_control_face(dc,area,ui,body,enabled && (open || focused) ? c.focus
        : soft_outline(ui,body,enabled ? c.border : c.line,78));
    if (enabled && (open || hot)) {
        auto indicator = button;
        InflateRect(&indicator,-ui.px(2),-ui.px(2));
        const auto tint = open ? c.pressed : c.hover;
        detail::rounded_face(dc,indicator,ui,tint,tint,ui.px(metrics::controlCorner-1),1);
    }
    wchar_t selected[512]{};
    GetWindowTextW(control, selected, static_cast<int>(std::size(selected)));
    RECT caption{ui.px(8), 0, button.left - ui.px(4), area.bottom};
    if (rtl) caption = {button.right + ui.px(4), 0, area.right - ui.px(8), area.bottom};
    ui.text(dc, caption, selected, Type::body, text,
            DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX | (rtl ? DT_RIGHT | DT_RTLREADING : DT_LEFT));
    paint_chevron(dc,ui,{(button.left+button.right)/2,(button.top+button.bottom)/2},
                  enabled ? (open ? c.focus : c.muted) : c.disabledText,open);
}

void paint_dialog_button(HWND control, HDC dc, const Context& ui) noexcept {
    RECT area{};
    GetClientRect(control, &area);
    const auto& c = ui.colors();
    const auto style = GetWindowLongPtrW(control,GWL_STYLE);
    const auto kind = style & BS_TYPEMASK;
    const auto state = SendMessageW(control,BM_GETSTATE,0,0);
    const bool enabled = IsWindowEnabled(control) != FALSE;
    const bool hot = enabled && GetPropW(control,dialogHotProperty);
    const bool down = enabled && (state & BST_PUSHED);
    const bool toggle = is_checkbox(kind);
    const bool primary = kind == BS_DEFPUSHBUTTON && enabled;
    const auto bg = primary ? (down ? c.accentPressed : hot ? c.accentHover : c.accent)
        : down ? c.pressed : hot ? c.hover : enabled ? c.surface : c.subtle;
    const auto fg = primary ? c.onAccent : enabled ? c.text : c.disabledText;
    fill(dc,area,c.surface);
    auto label = area;
    if (toggle) {
        const int size = ui.px(14), inset = ui.px(2), top = (area.bottom - size) / 2;
        const bool onRight = (style & BS_LEFTTEXT) != 0;
        const LONG left = onRight ? area.right - size - inset : inset;
        const RECT box{left,top,left+size,top+size};
        const auto stateValue = SendMessageW(control,BM_GETCHECK,0,0);
        const bool marked = stateValue != BST_UNCHECKED;
        const auto face = marked ? (enabled ? c.accent : c.line) : bg;
        paint_control_face(dc,box,ui,face,marked ? face : enabled ? c.border : c.line);
        if (stateValue == BST_INDETERMINATE) {
            const LONG mid = (box.top+box.bottom)/2;
            fill(dc,{box.left+ui.px(4),mid,box.right-ui.px(4),mid+ui.px(1)},enabled ? c.onAccent : c.disabledText);
        } else if (marked) {
            ui.text(dc,box,L"✓",Type::strong,enabled ? c.onAccent : c.disabledText,
                    DT_SINGLELINE | DT_VCENTER | DT_CENTER);
        }
        if (onRight) label.right = box.left - ui.px(7);
        else label.left = box.right + ui.px(7);
    } else paint_control_face(dc,area,ui,bg,primary ? bg : soft_outline(ui,bg,enabled ? c.border : c.line,56));
    wchar_t name[256]{};
    GetWindowTextW(control, name, static_cast<int>(std::size(name)));
    const auto cues = SendMessageW(control, WM_QUERYUISTATE, 0, 0);
    ui.text(dc, label, name, primary ? Type::strong : Type::body, fg,
            DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | (toggle ? DT_LEFT : DT_CENTER) |
            (cues & UISF_HIDEACCEL ? DT_HIDEPREFIX : 0));
    if (enabled && (state & BST_FOCUS) && !(cues & UISF_HIDEFOCUS)) {
        InflateRect(&area, -ui.px(2), -ui.px(2));
        frame(dc, area, primary ? c.onAccent : c.focus, ui.px(1));
    }
}

// Some native controls draw synchronously while accepting state changes.
// Let the control update its state, then present only the Core frame.
LRESULT apply_control_state(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) noexcept {
    const bool visible = IsWindowVisible(hwnd) != FALSE;
    if (visible) DefSubclassProc(hwnd,WM_SETREDRAW,FALSE,0);
    const auto result = DefSubclassProc(hwnd,message,wp,lp);
    if (IsWindow(hwnd)) {
        if (visible) DefSubclassProc(hwnd,WM_SETREDRAW,TRUE,0);
        InvalidateRect(hwnd,nullptr,FALSE);
    }
    return result;
}

LRESULT CALLBACK dialog_control_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
                                      UINT_PTR id, DWORD_PTR ref) noexcept {
    const auto& ui = *reinterpret_cast<const Context*>(ref);
    if (message == WM_NCDESTROY) {
        RemovePropW(hwnd,dialogHotProperty);
        RemoveWindowSubclass(hwnd, dialog_control_proc, id);
        return DefSubclassProc(hwnd, message, wp, lp);
    }
    if (message == WM_MOUSELEAVE || message == WM_ENABLE || (message == WM_SHOWWINDOW && !wp)) {
        if (RemovePropW(hwnd,dialogHotProperty)) InvalidateRect(hwnd,nullptr,FALSE);
    }
    if (ui.high_contrast()) return DefSubclassProc(hwnd, message, wp, lp);
    if (id != 1 && message == WM_MOUSEMOVE && IsWindowEnabled(hwnd) && !GetPropW(hwnd,dialogHotProperty)) {
        TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,hwnd,0};
        if (TrackMouseEvent(&event) && SetPropW(hwnd,dialogHotProperty,reinterpret_cast<HANDLE>(1)))
            InvalidateRect(hwnd,nullptr,FALSE);
    }
    const auto paint = id == 1 ? paint_group : id == 2 ? paint_combo : paint_dialog_button;
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT region{};
        const auto dc = BeginPaint(hwnd, &region);
        // Group boxes leave the child area transparent.
        if (id == 1) paint(hwnd,dc,ui);
        else {
            thread_local detail::PaintBuffer buffer;
            buffer.draw(dc,region.rcPaint,[&](HDC target) { paint(hwnd,target,ui); });
        }
        EndPaint(hwnd, &region);
        return 0;
    }
    case WM_PRINTCLIENT: paint(hwnd, reinterpret_cast<HDC>(wp), ui); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_ENABLE: case WM_SETTEXT: case CB_SETCURSEL: case CB_RESETCONTENT:
    case BM_SETSTYLE: case BM_SETCHECK: case BM_SETSTATE:
        return apply_control_state(hwnd,message,wp,lp);
    }
    const auto result = DefSubclassProc(hwnd, message, wp, lp);
    switch (message) {
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_UPDATEUISTATE:
    case CB_SHOWDROPDOWN: case WM_KEYUP:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    }
    return result;
}

void theme_combo_popup(HWND combo, const Context& ui) noexcept {
    COMBOBOXINFO info{};
    info.cbSize = sizeof(info);
    if (GetComboBoxInfo(combo, &info) && info.hwndList)
        SetWindowTheme(info.hwndList, ui.high_contrast() ? nullptr : L"", ui.high_contrast() ? nullptr : L"");
}

BOOL CALLBACK theme_dialog_child(HWND child, LPARAM data) noexcept {
    const auto& ui = *reinterpret_cast<const Context*>(data);
    ui.set_font(child);
    wchar_t klass[40]{};
    GetClassNameW(child, klass, static_cast<int>(std::size(klass)));
    const auto style = GetWindowLongPtrW(child, GWL_STYLE);
    if (CompareStringOrdinal(klass,-1,WC_BUTTONW,-1,TRUE) == CSTR_EQUAL) {
        const auto kind = style & BS_TYPEMASK;
        if (kind == BS_GROUPBOX)
            SetWindowSubclass(child, dialog_control_proc, 1, reinterpret_cast<DWORD_PTR>(&ui));
        else if (kind == BS_PUSHBUTTON || kind == BS_DEFPUSHBUTTON || is_checkbox(kind))
            SetWindowSubclass(child, dialog_control_proc, 3, reinterpret_cast<DWORD_PTR>(&ui));
    } else if (CompareStringOrdinal(klass,-1,WC_COMBOBOXW,-1,TRUE) == CSTR_EQUAL) {
        style_dialog_combo(child, ui);
    } else if (!_wcsicmp(klass,WC_LISTBOXW)) {
        (void)style_scrollbars(ui,child);
    } else if (!_wcsicmp(klass,WC_EDITW)) {
        if (style & ES_MULTILINE) (void)style_scrollbars(ui,child);
        if (has_native_control_edge(child)) {
            if (style & ES_MULTILINE) (void)style_content_frame(child,ui);
            else style_dialog_field(child,ui);
        }
    }
    return TRUE;
}

double smooth_step(double progress) noexcept;
RECT interpolate_rect(const RECT& from, const RECT& to, double progress) noexcept;

bool client_motion_enabled() noexcept {
    BOOL enabled{};
    return SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION,0,&enabled,0) && enabled;
}

// A single outstanding compositor wait serves all UI threads. Only HWNDs and
// tokens cross threads: controls can be destroyed or retargeted during a wait.
struct FrameBatch {
    struct Target { HWND window; UINT message; UINT_PTR token; };
    Target targets[16];
    unsigned count{};
    FrameBatch* next{};
};
SRWLOCK frameLock = SRWLOCK_INIT;
FrameBatch pendingFrames{};

UINT frame_message() noexcept {
    static const UINT message = RegisterWindowMessageW(L"FW3.UI.Core.AnimationFrame");
    return message;
}

UINT_PTR frame_token() noexcept {
    static std::atomic<UINT_PTR> next{1};
    auto token = next.fetch_add(1,std::memory_order_relaxed);
    if (!token) token = next.fetch_add(1,std::memory_order_relaxed);
    return token;
}

ULONGLONG motion_clock() noexcept {
    LARGE_INTEGER ticks{};
    QueryPerformanceCounter(&ticks);
    return ticks.QuadPart;
}

double elapsed_ms(ULONGLONG start) noexcept {
    static const double millisecondsPerTick = [] {
        LARGE_INTEGER frequency{};
        QueryPerformanceFrequency(&frequency);
        return 1000.0 / static_cast<double>(frequency.QuadPart);
    }();
    return static_cast<double>(motion_clock()-start) * millisecondsPerTick;
}

void CALLBACK deliver_frame(PTP_CALLBACK_INSTANCE, void*) noexcept {
    const bool ready = SUCCEEDED(DwmFlush());
    AcquireSRWLockExclusive(&frameLock);
    FrameBatch batch = pendingFrames;
    pendingFrames.count = 0;
    pendingFrames.next = nullptr;
    ReleaseSRWLockExclusive(&frameLock);
    for (auto* block = &batch; block;) {
        for (unsigned i = 0; i < block->count; ++i) {
            const auto& target = block->targets[i];
            PostMessageW(target.window,target.message,target.token,ready);
        }
        auto* next = block->next;
        if (block != &batch) delete block;
        block = next;
    }
}

bool request_frame(HWND hwnd, UINT message, UINT_PTR token) noexcept {
    if (!message || !hwnd) return false;
    AcquireSRWLockExclusive(&frameLock);
    auto* block = &pendingFrames;
    if (!block->count && !TrySubmitThreadpoolCallback(deliver_frame,nullptr,nullptr)) {
        ReleaseSRWLockExclusive(&frameLock);
        return false;
    }
    while (block->count == std::size(block->targets)) {
        if (!block->next) block->next = new(std::nothrow) FrameBatch{};
        block = block->next;
        if (!block) break;
    }
    if (block) block->targets[block->count++] = {hwnd,message,token};
    ReleaseSRWLockExclusive(&frameLock);
    return block != nullptr;
}

constexpr wchar_t revealProperty[] = L"FW3.Core.ButtonReveal";
constexpr DWORD revealDuration = 140;

void end_reveal(HWND hwnd) noexcept {
    if (RemovePropW(hwnd,revealProperty)) InvalidateRect(hwnd,nullptr,FALSE);
}

LRESULT CALLBACK button_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
                              UINT_PTR id, DWORD_PTR flags) noexcept {
    if (message == WM_ERASEBKGND && (GetWindowLongPtrW(hwnd,GWL_STYLE) & BS_TYPEMASK) == BS_OWNERDRAW)
        return 1;
    if (message == WM_SHOWWINDOW) {
        end_reveal(hwnd);
        if (wParam && !lParam && IsWindowVisible(GetParent(hwnd)) && client_motion_enabled()) {
            const auto start = static_cast<UINT_PTR>(motion_clock());
            if (SetPropW(hwnd,revealProperty,reinterpret_cast<HANDLE>(start)) &&
                !request_frame(hwnd,frame_message(),start)) end_reveal(hwnd);
        }
    } else if (message >= 0xc000 && message == frame_message()) {
        const auto start = reinterpret_cast<UINT_PTR>(GetPropW(hwnd,revealProperty));
        if (!start || start != wParam) return 0;
        if (lParam && elapsed_ms(start) < revealDuration && IsWindowVisible(hwnd) &&
            request_frame(hwnd,message,start))
            InvalidateRect(hwnd,nullptr,FALSE);
        else end_reveal(hwnd);
        return 0;
    } else if (message == WM_SETFOCUS || message == WM_LBUTTONDOWN || message == WM_KEYDOWN ||
               message == WM_NCDESTROY || message == WM_THEMECHANGED) {
        end_reveal(hwnd);
    }
    if (message == WM_GETDLGCODE && lParam) {
        const auto& key = *reinterpret_cast<const MSG*>(lParam);
        if (key.message == WM_KEYDOWN && key.wParam == VK_RETURN)
            return DefSubclassProc(hwnd, message, wParam, lParam) | DLGC_WANTMESSAGE;
    } else if (message == WM_KEYDOWN && wParam == VK_RETURN) {
        if ((lParam & (1L << 30)) == 0) SendMessageW(hwnd, BM_CLICK, 0, 0);
        return 0;
    } else if (message == WM_MOUSEMOVE && !(flags & hoverFlag)) {
        TRACKMOUSEEVENT request{sizeof(request), TME_LEAVE, hwnd, 0};
        if (TrackMouseEvent(&request)) {
            SetWindowSubclass(hwnd, button_proc, id, flags | hoverFlag);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
    } else if (message == WM_MOUSELEAVE) {
        SetWindowSubclass(hwnd, button_proc, id, flags & ~hoverFlag);
        InvalidateRect(hwnd, nullptr, FALSE);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, button_proc, id);
    }
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

constexpr int iconSamples = 4;
bool paint_tool_shape(HDC dc, UINT dpi, ToolIcon icon, POINT origin, COLORREF color,
                      int samples = 1, bool interiorOnly = false, bool outlineOnly = false) noexcept {
    const auto scale = [&](int dip) {
        return samples == 1 ? ui::scale(dip, dpi) : MulDiv(dip, static_cast<int>(dpi) * samples, baseDpi);
    };
    const LOGBRUSH ink{BS_SOLID, color, 0};
    const auto pen = samples == 1 ? CreatePen(PS_SOLID, scale(1), color) :
        ExtCreatePen(PS_GEOMETRIC | PS_SOLID | PS_ENDCAP_ROUND | PS_JOIN_ROUND, scale(1), &ink, 0, nullptr);
    if (!pen) return false;
    const auto previousPen = SelectObject(dc, pen);
    const auto previousBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    const auto point = [&](int x, int y) { return POINT{origin.x + scale(x), origin.y + scale(y)}; };
    const auto line = [&]<size_t N>(const POINT (&points)[N], bool mirror = false) {
        POINT scaled[N];
        for (size_t i = 0; i < N; ++i)
            scaled[i] = point(mirror ? 16 - points[i].x : points[i].x, points[i].y);
        Polyline(dc, scaled, static_cast<int>(N));
    };
    const auto curve = [&]<size_t N>(const POINT (&points)[N], bool mirror = false) {
        static_assert(N >= 4 && (N - 1) % 3 == 0);
        POINT scaled[N];
        for (size_t i = 0; i < N; ++i)
            scaled[i] = point(mirror ? 16 - points[i].x : points[i].x, points[i].y);
        PolyBezier(dc, scaled, static_cast<DWORD>(N));
    };
    const auto box = [&](int left, int top, int right, int bottom) {
        const auto a = point(left, top), b = point(std::min(right, 15), std::min(bottom, 15));
        const int diameter = scale(2);
        RoundRect(dc, a.x, a.y, b.x, b.y, diameter, diameter);
    };
    switch (icon) {
    case ToolIcon::none: case ToolIcon::count: break;
    case ToolIcon::home:
        line({{1,8},{8,2},{15,8}}); line({{3,7},{3,14},{6,14},{6,10},{10,10},{10,14},{13,14},{13,7}}); break;
    case ToolIcon::person: {
        const auto a = point(5,2), b = point(11,8);
        Ellipse(dc, a.x, a.y, b.x, b.y);
        curve({{2,14},{2,7},{14,7},{14,14}}); line({{2,14},{14,14}}); break;
    }
    case ToolIcon::star:
        line({{8,1},{10,6},{15,6},{11,9},{13,14},{8,11},{3,14},{5,9},{1,6},{6,6},{8,1}}); break;
    case ToolIcon::heart:
        curve({{8,14},{5,11},{1,8},{1,5},{1,1},{6,1},{8,5},{10,1},{15,1},{15,5},{15,8},{11,11},{8,14}}); break;
    case ToolIcon::pin: {
        curve({{8,15},{4,11},{3,8},{3,6},{3,0},{13,0},{13,6},{13,8},{12,11},{8,15}});
        const auto a = point(6,4), b = point(10,8);
        Ellipse(dc, a.x, a.y, b.x, b.y); break;
    }
    case ToolIcon::download: case ToolIcon::upload:
        line({{2,10},{2,14},{14,14},{14,10}});
        if (icon == ToolIcon::download) {
            line({{8,2},{8,10}}); line({{5,7},{8,10},{11,7}});
        } else {
            line({{8,10},{8,2}}); line({{5,5},{8,2},{11,5}});
        }
        break;
    case ToolIcon::bell:
        curve({{3,11},{5,9},{3,3},{8,3},{13,3},{11,9},{13,11}});
        line({{3,11},{13,11}}); curve({{6,13},{7,15},{9,15},{10,13}}); break;
    case ToolIcon::help: case ToolIcon::info: {
        const auto a = point(1,1), b = point(15,15);
        Ellipse(dc, a.x, a.y, b.x, b.y);
        if (icon == ToolIcon::help) {
            curve({{6,6},{6,3},{12,4},{9,7},{8,8},{8,8},{8,9}});
            line({{8,11},{8,12}});
        } else {
            line({{8,4},{8,5}}); line({{8,7},{8,12}});
        }
        break;
    }
    case ToolIcon::warning: {
        const auto a = point(1,1), b = point(15,15);
        Ellipse(dc,a.x,a.y,b.x,b.y);
        line({{8,4},{8,8}});
        line({{8,11},{8,12}});
        break;
    }
    case ToolIcon::lock: case ToolIcon::unlock:
        box(3,7,13,14);
        curve({{5,7},{5,0},{11,0},{11,icon == ToolIcon::lock ? 7 : 4}});
        line({{8,9},{8,12}}); break;
    case ToolIcon::menu:
        line({{2,4},{14,4}}); line({{2,8},{14,8}}); line({{2,12},{14,12}}); break;
    case ToolIcon::more:
        for (const int x : {3, 8, 13}) {
            const auto a = point(x - 1,7), b = point(x + 1,9);
            Ellipse(dc, a.x, a.y, b.x, b.y);
        }
        break;
    case ToolIcon::externalLink:
        line({{7,3},{2,3},{2,14},{13,14},{13,9}});
        line({{9,2},{14,2},{14,7}}); line({{14,2},{7,9}}); break;
    case ToolIcon::shield:
        line({{8,1},{14,4},{14,8},{12,12},{8,15},{4,12},{2,8},{2,4},{8,1}});
        line({{5,8},{7,10},{11,6}});
        break;
    case ToolIcon::network:
        box(2,2,14,13);
        line({{2,7},{14,7}});
        line({{5,5},{6,5}}); line({{5,10},{6,10}}); line({{9,10},{12,10}});
        break;
    case ToolIcon::folder:
        line({{2,13},{2,4}});
        curve({{2,4},{2,3},{3,3},{4,3},{6,3},{6,5},{8,5}});
        line({{8,5},{12,5}});
        curve({{12,5},{13,5},{13,6},{13,7}});
        line({{5,8},{14,8}});
        curve({{14,8},{15,8},{15,9},{14,10}});
        line({{14,10},{12,13}});
        curve({{12,13},{12,14},{11,14},{10,14}});
        line({{10,14},{3,14}});
        curve({{3,14},{2,14},{2,13},{3,12},{4,10},{4,8},{5,8}}); break;
    case ToolIcon::tree:
        line({{3,2},{3,13},{8,13}}); line({{3,7},{8,7}}); box(8,5,15,9); box(8,11,15,15); break;
    case ToolIcon::refresh: {
        const auto a = point(2,2), b = point(14,14), start = point(13,5), end = point(13,11);
        Arc(dc, a.x, a.y, b.x, b.y, start.x, start.y, end.x, end.y);
        line({{14,1},{14,6},{9,6}}); break;
    }
    case ToolIcon::explorer:
        line({{7,4},{2,4},{2,14},{12,14},{12,9}}); line({{8,2},{14,2},{14,8}});
        line({{7,9},{14,2}}); break;
    case ToolIcon::hierarchy:
        box(6,1,11,5); box(1,11,6,15); box(10,11,15,15);
        line({{8,5},{8,8},{3,8},{3,11}}); line({{8,8},{12,8},{12,11}}); break;
    case ToolIcon::settings:
        line({{2,5},{5,5}}); line({{9,5},{14,5}}); box(5,3,9,7);
        line({{2,11},{8,11}}); line({{12,11},{14,11}}); box(8,9,12,13); break;
    case ToolIcon::files:
        line({{4,3},{4,1},{12,1},{15,4},{15,12},{12,12}}); box(1,4,12,15);
        line({{4,8},{9,8}}); line({{4,11},{9,11}}); break;
    case ToolIcon::filter:
        line({{1,3},{15,3},{10,8},{10,13},{6,15},{6,8},{1,3}}); break;
    case ToolIcon::history: {
        const auto a = point(2,2), b = point(15,15), start = point(2,8), end = point(6,2);
        Arc(dc, a.x, a.y, b.x, b.y, start.x, start.y, end.x, end.y);
        line({{2,3},{2,8},{7,8}}); line({{9,5},{9,9},{12,11}}); break;
    }
    case ToolIcon::visible:
    case ToolIcon::hide: {
        curve({{1,8},{5,2},{11,2},{15,8},{11,14},{5,14},{1,8}});
        if(icon==ToolIcon::hide) line({{1,15},{15,1}});
        else {
            const auto a=point(5,5),b=point(11,11);
            Ellipse(dc,a.x,a.y,b.x,b.y);
        }
        break;
    }
    case ToolIcon::layerLock:
        box(3,7,13,15);
        curve({{5,7},{5,4},{5,2},{8,2},{11,2},{11,4},{11,7}});
        line({{8,10},{8,12}});
        break;
    case ToolIcon::layerMask: {
        box(1,3,15,13);
        const auto a=point(5,5),b=point(12,12);
        Ellipse(dc,a.x,a.y,b.x,b.y);
        break;
    }
    case ToolIcon::alignObjects:
        line({{3,1},{3,15}});
        box(5,3,14,6);
        box(5,10,11,13);
        break;
    case ToolIcon::maskInvert:
        box(2,2,14,14);
        line({{3,13},{13,3}});
        line({{5,12},{12,5},{12,12},{5,12}});
        line({{8,11},{11,8},{11,11},{8,11}});
        break;
    case ToolIcon::rasterize:
        box(2,2,14,14);
        line({{6,2},{6,14}});line({{10,2},{10,14}});
        line({{2,6},{14,6}});line({{2,10},{14,10}});
        break;
    case ToolIcon::search: {
        const auto a = point(1,1), b = point(12,12);
        Ellipse(dc, a.x, a.y, b.x, b.y);
        line({{10,10},{15,15}}); break;
    }
    case ToolIcon::close:
        line({{3,3},{13,13}}); line({{13,3},{3,13}}); break;
    case ToolIcon::minimize:
        line({{3,11},{13,11}}); break;
    case ToolIcon::apply:
        line({{2,8},{6,12},{14,4}}); break;
    case ToolIcon::edit:
        line({{2,11},{11,2},{14,5},{5,14},{2,14},{2,11}});
        line({{9,4},{12,7}}); break;
    case ToolIcon::remove:
        line({{2,4},{14,4}}); curve({{6,4},{6,1},{10,1},{10,4}});
        line({{4,6},{5,12}}); line({{12,6},{11,12}});
        curve({{5,12},{5,14},{6,14},{8,14},{10,14},{11,14},{11,12}});
        line({{8,7},{8,11}}); break;
    case ToolIcon::restore:
        line({{5,3},{2,6},{5,9}}); line({{2,6},{9,6}});
        curve({{9,6},{15,6},{15,14},{9,14}}); line({{9,14},{6,14}}); break;
    case ToolIcon::mailReply:
        line({{7,5},{7,2},{2,7},{7,12},{7,9}});
        curve({{7,9},{11,9},{13,10},{15,13},{14,8},{11,5},{7,5}}); break;
    case ToolIcon::mailReplyAll:
        line({{5,3},{1,7},{5,11}});
        line({{9,5},{9,2},{4,7},{9,12},{9,9}});
        curve({{9,9},{12,9},{14,11},{15,13},{14,8},{12,5},{9,5}}); break;
    case ToolIcon::mailForward:
        line({{9,5},{9,2},{14,7},{9,12},{9,9}});
        curve({{9,9},{5,9},{3,10},{1,13},{2,8},{5,5},{9,5}}); break;
    case ToolIcon::mailSend:
        line({{1,6},{15,2},{11,15},{7,10},{1,6}});
        line({{7,10},{15,2}}); break;
    case ToolIcon::mailInbox:
        line({{1,8},{4,3},{12,3},{15,8}});
        curve({{15,8},{15,13},{15,14},{13,14}}); line({{13,14},{3,14}});
        curve({{3,14},{1,14},{1,13},{1,8}});
        line({{1,8},{5,8}}); curve({{5,8},{5,12},{11,12},{11,8}});
        line({{11,8},{15,8}}); break;
    case ToolIcon::mailDraft:
        line({{3,1},{10,1},{13,4},{13,7}}); line({{3,1},{3,14},{8,14}});
        line({{10,1},{10,4},{13,4}}); line({{6,6},{10,6}}); line({{6,9},{9,9}});
        line({{10,13},{14,9},{15,10},{11,14},{9,15},{10,13}}); break;
    case ToolIcon::mailRead:
        line({{2,7},{8,2},{14,7},{14,14},{2,14},{2,7}});
        line({{2,7},{8,11},{14,7}}); break;
    case ToolIcon::mailUnread:
        box(1,3,15,13); line({{1,3},{8,9},{15,3}}); break;
    case ToolIcon::mailFlag:
        line({{3,15},{3,2},{13,2},{10,6},{13,10},{3,10}}); break;
    case ToolIcon::mailAccount:
        box(1,2,15,14); box(4,5,7,8);
        line({{3,11},{8,11}}); line({{10,6},{13,6}}); line({{10,9},{13,9}}); break;
    case ToolIcon::clock: {
        const auto a = point(1,1), b = point(15,15);
        Ellipse(dc,a.x,a.y,b.x,b.y);
        line({{8,3},{8,8},{11,10}});
        break;
    }
    case ToolIcon::addressBook:
        box(3,1,14,15);
        line({{1,4},{5,4}}); line({{1,8},{5,8}}); line({{1,12},{5,12}});
        line({{8,6},{11,6}}); line({{7,10},{12,10}});
        break;
    case ToolIcon::database: {
        const auto top = point(2,1), bottom = point(14,7);
        Ellipse(dc,top.x,top.y,bottom.x,bottom.y);
        line({{2,4},{2,12}}); line({{14,4},{14,12}});
        curve({{2,8},{2,12},{14,12},{14,8}});
        curve({{2,12},{2,16},{14,16},{14,12}}); break;
    }
    case ToolIcon::processor:
        box(4,4,13,13); box(6,6,11,11);
        for(int pin:{6,10}){
            line({{pin,2},{pin,4}}); line({{pin,12},{pin,14}});
            line({{2,pin},{4,pin}}); line({{12,pin},{14,pin}});
        }
        break;
    case ToolIcon::memory:
        box(1,4,15,11); box(3,6,7,9); box(9,6,13,9);
        for(int pin:{3,6,9,12}) line({{pin,11},{pin,13}});
        break;
    case ToolIcon::microphone:
        curve({{5,5},{5,1},{11,1},{11,5}}); line({{5,5},{5,8}}); line({{11,5},{11,8}});
        curve({{5,8},{5,12},{11,12},{11,8}}); curve({{2,7},{2,15},{14,15},{14,7}});
        line({{8,13},{8,15}}); break;
    case ToolIcon::recordOutput: {
        box(1,2,15,12); line({{5,14},{11,14}}); const auto a=point(6,5), b=point(10,9);
        Ellipse(dc,a.x,a.y,b.x,b.y); break;
    }
    case ToolIcon::splitClip:
        box(1,4,6,12); box(10,4,15,12); line({{8,1},{8,15}}); break;
    case ToolIcon::motionFrames:
        line({{4,3},{1,3},{1,13},{4,13}}); line({{12,3},{15,3},{15,13},{12,13}});
        line({{6,4},{11,8},{6,12},{6,4}}); break;
    case ToolIcon::solo:
        curve({{12,4},{4,-1},{1,7},{8,8}}); curve({{8,8},{15,9},{12,17},{4,12}}); break;
    case ToolIcon::graphicsCard: {
        box(3,4,15,12);
        const auto a=point(6,5), b=point(12,11);
        Ellipse(dc,a.x,a.y,b.x,b.y);
        line({{1,3},{1,13}}); line({{1,6},{3,6}}); line({{5,12},{5,14},{10,14},{10,12}});
        break;
    }
    case ToolIcon::stop:
        box(3,3,13,13); break;
    case ToolIcon::play:
        line({{5,2},{13,8},{5,14},{5,2}}); break;
    case ToolIcon::pause:
        line({{5,2},{5,15}}); line({{11,2},{11,15}}); break;
    case ToolIcon::forwardFive:
    case ToolIcon::backFive: {
        const bool back = icon == ToolIcon::backFive;
        curve({{13,6},{8,1},{2,4},{2,9},{2,15},{10,17},{13,12}}, back);
        line({{13,2},{13,6},{9,6}}, back);
        line({{10,8},{7,8},{7,10},{10,10},{10,12},{7,12}});
        break;
    }
    case ToolIcon::subtitles:
        box(1,3,15,13);
        line({{4,8},{6,8}}); line({{8,8},{12,8}});
        line({{4,10},{8,10}}); line({{10,10},{12,10}}); break;
    case ToolIcon::playlist:
        line({{2,4},{14,4}}); line({{2,8},{9,8}}); line({{2,12},{9,12}});
        line({{11,7},{15,10},{11,13},{11,7}}); break;
    case ToolIcon::volume:
    case ToolIcon::volumeMuted:
        line({{2,6},{5,6},{8,3},{8,13},{5,10},{2,10},{2,6}});
        if (icon == ToolIcon::volumeMuted) {
            line({{11,6},{15,10}}); line({{15,6},{11,10}});
        } else {
            curve({{11,5},{13,7},{13,9},{11,11}});
            curve({{13,3},{16,6},{16,10},{13,13}});
        }
        break;
    case ToolIcon::fullscreen:
        line({{2,6},{2,2},{6,2}}); line({{10,2},{14,2},{14,6}});
        line({{14,10},{14,14},{10,14}}); line({{6,14},{2,14},{2,10}}); break;
    case ToolIcon::exitFullscreen:
        line({{2,6},{6,6},{6,2}}); line({{10,2},{10,6},{14,6}});
        line({{14,10},{10,10},{10,14}}); line({{6,14},{6,10},{2,10}}); break;
    case ToolIcon::newFile:
        line({{3,1},{10,1},{14,5},{14,15},{3,15},{3,1}});
        line({{10,1},{10,5},{14,5}}); line({{6,10},{11,10}}); line({{8,8},{8,12}}); break;
    case ToolIcon::add:
        line({{3,8},{13,8}}); line({{8,3},{8,13}}); break;
    case ToolIcon::redo:
        line({{11,3},{14,6},{11,9}}); line({{14,6},{7,6}});
        curve({{7,6},{1,6},{1,14},{7,14}}); line({{7,14},{10,14}}); break;
    case ToolIcon::brush:
        line({{6,9},{11,3},{13,2},{15,3},{14,5},{9,11},{6,9}});
        curve({{6,9},{3,9},{5,12},{1,14},{5,15},{8,14},{9,11}});
        line({{8,7},{11,9}});break;
    case ToolIcon::cloneStamp:
        curve({{5,9},{7,7},{5,6},{5,4},{5,1},{11,1},{11,4},{11,6},{9,7},{11,9}});
        box(3,9,13,12);
        line({{2,14},{14,14}});break;
    case ToolIcon::clipboard:
        line({{5,3},{2,3},{2,15},{14,15},{14,3},{11,3}});
        box(5,1,12,5);
        line({{5,8},{11,8}});line({{5,11},{10,11}});break;
    case ToolIcon::scissors: {
        const auto a=point(1,9),b=point(6,14),c=point(10,9),d=point(15,14);
        Ellipse(dc,a.x,a.y,b.x,b.y);Ellipse(dc,c.x,c.y,d.x,d.y);
        line({{5,10},{12,2}});line({{11,10},{4,2}});break;
    }
    case ToolIcon::imageResize:
        box(1,1,16,16);
        line({{4,8},{4,4},{8,4}});line({{4,4},{12,12}});
        line({{8,12},{12,12},{12,8}});break;
    case ToolIcon::canvasResize:
        box(2,2,15,15);box(5,5,12,12);
        line({{0,2},{3,2}});line({{13,14},{16,14}});
        line({{2,0},{2,3}});line({{14,13},{14,16}});break;
    case ToolIcon::rotateRight:case ToolIcon::rotateLeft: {
        const bool mirror = icon == ToolIcon::rotateLeft;
        curve({{2,10},{2,6},{5,3},{9,3},{11,3},{13,4},{14,6}},mirror);
        line({{14,2},{14,6},{10,6}},mirror);box(5,9,12,16);break;
    }
    case ToolIcon::angleGuide:
        line({{2,14},{14,14}});line({{2,14},{13,3}});curve({{8,14},{8,12},{7,11},{6,10}});break;
    case ToolIcon::flipHorizontal:
        line({{8,1},{8,15}});line({{6,4},{2,8},{6,12},{6,4}});
        line({{10,4},{14,8},{10,12},{10,4}});break;
    case ToolIcon::flipVertical:
        line({{1,8},{15,8}});line({{4,6},{8,2},{12,6},{4,6}});
        line({{4,10},{8,14},{12,10},{4,10}});break;
    case ToolIcon::toneCurve:
        line({{2,2},{2,14},{15,14}});
        curve({{3,12},{7,12},{7,4},{14,4}});box(7,7,10,10);break;
    case ToolIcon::histogram:
        line({{1,14},{15,14}});box(2,10,5,14);box(6,5,9,14);box(10,2,13,14);break;
    case ToolIcon::exposure: {
        const auto a=point(5,5),b=point(12,12);
        Ellipse(dc,a.x,a.y,b.x,b.y);
        line({{8,1},{8,3}});line({{8,13},{8,15}});
        line({{1,8},{3,8}});line({{13,8},{15,8}});
        line({{3,3},{4,4}});line({{12,12},{13,13}});
        line({{3,13},{4,12}});line({{12,4},{13,3}});break;
    }
    case ToolIcon::temperature:
        line({{6,10},{6,3},{7,2},{9,2},{10,3},{10,10}});
        curve({{10,10},{14,14},{9,17},{6,14},{5,13},{5,11},{6,10}});
        line({{8,6},{8,13}});line({{12,4},{14,4}});line({{12,7},{14,7}});break;
    case ToolIcon::tonalSplit: {
        const auto a=point(2,2),b=point(15,15);
        const auto brush=CreateSolidBrush(color);
        if(brush) {
            const auto old=SelectObject(dc,brush);
            const auto top=point(8,2),bottom=point(8,15);
            Chord(dc,a.x,a.y,b.x,b.y,bottom.x,bottom.y,top.x,top.y);
            SelectObject(dc,old);
            DeleteObject(brush);
        }
        if (!interiorOnly) Ellipse(dc,a.x,a.y,b.x,b.y);
        break;
    }
    case ToolIcon::sparkles:
        line({{7,1},{9,6},{14,8},{9,10},{7,15}});
        line({{7,15},{5,10},{0,8},{5,6},{7,1}});
        line({{13,1},{13,5}});line({{11,3},{15,3}});break;
    case ToolIcon::blur:
        curve({{8,1},{6,5},{3,8},{3,11},{3,17},{13,17},{13,11},{13,8},{10,5},{8,1}});
        curve({{6,9},{4,12},{7,13},{8,13}});break;
    case ToolIcon::sharpen:
        line({{2,14},{8,2},{14,14},{2,14}});line({{2,11},{6,8},{8,10},{14,5}});break;
    case ToolIcon::exportFile:
        line({{7,2},{2,2},{2,14},{13,14},{13,11}});line({{5,7},{15,7}});
        line({{11,3},{15,7},{11,11}});break;
    case ToolIcon::eraser:
        line({{2,10},{9,3},{11,3},{15,7},{15,8},{9,14},{6,14},{2,10}});
        line({{6,6},{12,11}});line({{9,14},{15,14}});break;
    case ToolIcon::marquee:
        for (const int offset : {2, 7, 12}) {
            line({{offset,2},{offset+2,2}}); line({{offset,14},{offset+2,14}});
            line({{2,offset},{2,offset+2}}); line({{14,offset},{14,offset+2}});
        }
        break;
    case ToolIcon::palette: {
        if (!interiorOnly) {
            curve({{8,2},{12,2},{15,5},{15,8},{15,11},{10,8},{10,11},{10,13},{10,15},{7,14}});
            curve({{7,14},{3,14},{1,11},{1,8},{1,4},{4,2},{8,2}});
        }
        const auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));
        const auto paint=SetDCBrushColor(dc,color);
        for(const auto p : {POINT{4,8},POINT{6,5},POINT{10,5}}) {
            const auto a=point(p.x,p.y),b=point(p.x+2,p.y+2);
            Ellipse(dc,a.x,a.y,b.x,b.y);
        }
        SetDCBrushColor(dc,paint);
        SelectObject(dc,brush);
        break;
    }
    case ToolIcon::strokeWidth: {
        const auto smallStart = point(1,7), smallEnd = point(5,11);
        const auto largeStart = point(7,4), largeEnd = point(16,13);
        Ellipse(dc,smallStart.x,smallStart.y,smallEnd.x,smallEnd.y);
        Ellipse(dc,largeStart.x,largeStart.y,largeEnd.x,largeEnd.y);
        break;
    }
    case ToolIcon::picture: {
        box(1,2,16,15);
        const auto sun = point(4,4), sunEnd = point(7,7);
        Ellipse(dc,sun.x,sun.y,sunEnd.x,sunEnd.y);
        line({{2,12},{6,9},{9,11},{12,7},{15,10}}); break;
    }
    case ToolIcon::imageInsert:
        line({{15,7},{15,2},{1,2},{1,14},{7,14}});
        box(4,4,6,6); line({{2,11},{5,8},{8,10}});
        line({{9,11},{15,11}}); line({{12,8},{12,14}}); break;
    case ToolIcon::annotationArrow:
        line({{2,14},{14,2},{14,9}});
        line({{7,2},{14,2}}); break;
    case ToolIcon::crop:
        line({{4,1},{4,12},{15,12}});
        line({{1,4},{12,4},{12,15}}); break;
    case ToolIcon::terminal:
        box(1,2,16,15); line({{4,6},{7,9},{4,12}}); line({{9,12},{13,12}}); break;
    case ToolIcon::ellipseSelect: {
        const auto a=point(1,3),b=point(16,14);
        for(int segment=0;segment<8;++segment) {
            const double angle=segment*0.7853981634;
            const auto at=[&](double t) {
                return point(int(std::lround(8+7*std::cos(t))),int(std::lround(8-5*std::sin(t))));
            };
            const auto start=at(angle+0.12),end=at(angle+0.52);
            Arc(dc,a.x,a.y,b.x,b.y,start.x,start.y,end.x,end.y);
        }
        break;
    }
    case ToolIcon::lasso: {
        curve({{5,11},{0,10},{1,5},{4,4},{7,2},{14,2},{15,6},{16,9},{12,11},{8,11}});
        curve({{8,11},{3,10},{10,6},{9,12},{8,15},{5,15},{2,15}});break;
    }
    case ToolIcon::polygonLasso:
        line({{3,4},{11,2},{15,8},{10,13},{4,11},{3,4}});
        box(2,3,5,6); line({{4,11},{2,15},{6,15}}); break;
    case ToolIcon::wand:
        line({{3,14},{2,13},{9,6},{11,8},{4,15},{3,14}});
        line({{8,7},{10,9}});line({{12,1},{13,3},{15,4},{13,5},{12,7},{11,5},{9,4},{11,3}});
        line({{11,3},{12,1}});break;
    case ToolIcon::eyedropper:
        curve({{9,5},{12,0},{16,3},{14,6}});
        line({{7,5},{11,9}});line({{9,5},{14,6},{11,9}});
        line({{8,6},{3,11},{3,13},{2,14},{3,15},{5,14},{7,14},{11,9}});break;
    case ToolIcon::selectionOptions:
        box(2,2,10,10); box(6,6,15,15); break;
    case ToolIcon::groupObjects:
        box(4,4,8,8); box(9,9,13,13);
        line({{2,5},{2,2},{5,2}}); line({{12,2},{15,2},{15,5}});
        line({{15,12},{15,15},{12,15}}); line({{5,15},{2,15},{2,12}}); break;
    case ToolIcon::outlineWidth:
        line({{2,3},{14,3}});
        box(2,6,14,7);
        box(2,10,14,13); line({{2,11},{14,11}}); line({{2,12},{14,12}}); break;
    case ToolIcon::elbowArrow:
        line({{2,13},{2,5},{14,5}}); line({{10,1},{14,5},{10,9}}); break;
    case ToolIcon::ungroupObjects:
        box(2,2,7,7); box(10,10,15,15);
        line({{6,11},{2,15},{2,11}}); line({{2,15},{6,15}});
        line({{11,6},{15,2},{11,2}}); line({{15,2},{15,6}}); break;
    case ToolIcon::layerAdd:
        line({{1,5},{8,2},{15,5},{8,8},{1,5}}); line({{1,8},{6,10}});
        line({{1,11},{6,13}}); line({{8,12},{15,12}}); line({{11,9},{11,15}}); break;
    case ToolIcon::layerMerge:
        line({{1,5},{8,2},{15,5},{8,8},{1,5}}); line({{1,8},{5,10}}); line({{15,8},{11,10}});
        line({{8,8},{8,15}}); line({{5,12},{8,15},{11,12}}); break;
    case ToolIcon::down:
        line({{8,2},{8,13}}); line({{4,9},{8,13},{12,9}}); break;
    case ToolIcon::movePixels:
        line({{8,1},{8,15}}); line({{1,8},{15,8}});
        line({{5,4},{8,1},{11,4}}); line({{5,12},{8,15},{11,12}});
        line({{4,5},{1,8},{4,11}}); line({{12,5},{15,8},{12,11}}); break;
    case ToolIcon::dimensionWidth:
        line({{2,3},{2,13}}); line({{14,3},{14,13}}); line({{4,8},{12,8}});
        line({{6,6},{4,8},{6,10}}); line({{10,6},{12,8},{10,10}}); break;
    case ToolIcon::dimensionHeight:
        line({{3,2},{13,2}}); line({{3,14},{13,14}}); line({{8,4},{8,12}});
        line({{6,6},{8,4},{10,6}}); line({{6,10},{8,12},{10,10}}); break;
    case ToolIcon::pageSingle:
        box(4,1,13,16); break;
    case ToolIcon::pageFacing:
        box(1,2,8,15); box(9,2,16,15); break;
    case ToolIcon::fitPage:
        box(5,4,12,13);
        line({{1,5},{1,1},{5,1}}); line({{11,1},{15,1},{15,5}});
        line({{15,11},{15,15},{11,15}}); line({{5,15},{1,15},{1,11}}); break;
    case ToolIcon::actualSize:
        line({{1,6},{3,4},{3,12}}); line({{13,6},{15,4},{15,12}});
        line({{8,6},{8,7}}); line({{8,9},{8,10}}); break;
    case ToolIcon::continuousPages:
        box(4,1,13,8); box(4,9,13,16); break;
    case ToolIcon::opacity: {
        const auto a=point(1,1),b=point(15,15);
        if(!outlineOnly) {
            const auto brush=SelectObject(dc,GetStockObject(DC_BRUSH));
            const auto inkColor=SetDCBrushColor(dc,color);
            const auto stroke=SelectObject(dc,GetStockObject(NULL_PEN));
            const auto top=point(8,1),bottom=point(8,15);
            Chord(dc,a.x,a.y,b.x,b.y,top.x,top.y,bottom.x,bottom.y);
            // Entire cells inside the rim stay distinct at 16 px.
            for(const auto cell:{POINT{8,2},POINT{10,4},POINT{8,6},POINT{12,6},
                                 POINT{10,8},POINT{8,10},POINT{12,10},POINT{10,12}}) {
                const auto from=point(cell.x,cell.y),to=point(cell.x+2,cell.y+2);
                Rectangle(dc,from.x,from.y,to.x,to.y);
            }
            SelectObject(dc,stroke);
            SetDCBrushColor(dc,inkColor);
            SelectObject(dc,brush);
        }
        if(!interiorOnly) Ellipse(dc,a.x,a.y,b.x,b.y);
        break;
    }
    case ToolIcon::dockPanel:
        box(1,3,16,14);line({{11,3},{11,13}});line({{13,6},{14,6}});
        line({{13,9},{14,9}});break;
    case ToolIcon::collapsePane:
        line({{4,10},{8,6},{12,10}});break;
    case ToolIcon::expandPane:
        line({{4,6},{8,10},{12,6}});break;
    case ToolIcon::fillBucket: {
        // Eighths of a DIP keep the rounded corners and the small drop distinct.
        const auto draw=[&]<size_t N>(const POINT (&path)[N],const BYTE (&types)[N]) {
            POINT scaled[N];
            for(size_t i=0;i<N;++i) scaled[i]={
                origin.x+MulDiv(path[i].x,scale(16),128),
                origin.y+MulDiv(path[i].y,scale(16),128)};
            PolyDraw(dc,scaled,types,int(N));
        };
        constexpr BYTE m=PT_MOVETO,l=PT_LINETO,c=PT_BEZIERTO,end=PT_BEZIERTO|PT_CLOSEFIGURE;
        draw({{59,16},{113,70},{100,75},{58,116},{55,119},{51,119},{48,116},
              {9,77},{5,73},{5,69},{9,65},{59,16}},
             {m,l,l,l,c,c,c,l,c,c,c,l|PT_CLOSEFIGURE});
        draw({{28,46},{28,21},{28,6},{49,6},{49,21},{49,69}},{m,l,c,c,c,l});
        draw({{112,86},{110,91},{105,97},{105,101},{105,111},{119,111},{119,101},
              {119,97},{114,91},{112,86}},{m,c,c,c,c,c,c,c,c,end});
        break;
    }
    case ToolIcon::gradient: {
        box(1,3,16,14);
        // The supersampled icon mask uses white on black. Keep the outline for paths.
        if(samples>1) {
            const auto a=point(1,3), b=point(15,14);
            const auto old=GetDCBrushColor(dc);
            for(LONG x=a.x;x<b.x;++x) {
                const int value=MulDiv(b.x-x,255,b.x-a.x);
                SetDCBrushColor(dc,RGB(value,value,value));
                const RECT strip{x,a.y,x+1,b.y};
                FillRect(dc,&strip,static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
            }
            SetDCBrushColor(dc,old);
            box(1,3,16,14);
        }
        break;
    }
    case ToolIcon::grid:
        box(1,1,16,16);
        line({{6,2},{6,14}});line({{10,2},{10,14}});
        line({{2,6},{14,6}});line({{2,10},{14,10}});break;
    case ToolIcon::objectPointer:
        line({{3,1},{13,10},{9,10},{11,14},{8,15},{6,11},{3,14},{3,1}});break;
    case ToolIcon::textTool:
        line({{2,5},{2,3},{14,3},{14,5}});
        line({{8,3},{8,14}});line({{5,14},{11,14}});break;
    case ToolIcon::textBold:
        line({{4,2},{4,14},{5,14},{5,2}});
        curve({{4,2},{10,2},{12,2},{12,5},{12,7},{9,8},{4,8}});
        curve({{4,8},{11,8},{13,8},{13,11},{13,14},{10,14},{4,14}}); break;
    case ToolIcon::textItalic:
        line({{7,2},{13,2}}); line({{10,2},{6,14}}); line({{3,14},{9,14}}); break;
    case ToolIcon::textUnderline:
        curve({{4,2},{4,6},{3,11},{8,11},{13,11},{12,6},{12,2}});
        line({{2,14},{14,14}}); break;
    case ToolIcon::textAlignLeft:
    case ToolIcon::textAlignCenter:
    case ToolIcon::textAlignRight: {
        const int start = icon == ToolIcon::textAlignLeft ? 2 : icon == ToolIcon::textAlignCenter ? 5 : 8;
        line({{2,3},{14,3}}); line({{start,6},{start+6,6}});
        line({{2,9},{14,9}}); line({{start,12},{start+6,12}});
        break;
    }
    case ToolIcon::indentDecrease:
    case ToolIcon::indentIncrease: {
        line({{2,3},{14,3}}); line({{8,6},{14,6}}); line({{8,9},{14,9}}); line({{2,12},{14,12}});
        const int tip = icon == ToolIcon::indentIncrease ? 6 : 2;
        const int back = 8-tip;
        line({{back,5},{tip,8},{back,11}});
        break;
    }
    case ToolIcon::lineSpacing:
        for (int y : {3,8,13}) line({{8,y},{15,y}});
        line({{4,2},{4,14}});
        line({{1,5},{4,2},{7,5}});
        line({{1,11},{4,14},{7,11}});
        break;
    case ToolIcon::chevronDown:
        line({{4,6},{8,10},{12,6}}); break;
    case ToolIcon::horizontalRule:
        line({{1,8},{15,8}}); break;
    case ToolIcon::hyperlink:
        curve({{7,5},{8,4},{10,1},{12,2},{15,3},{15,5},{14,6},{14,7},{12,9},{11,9}});
        curve({{9,11},{8,12},{6,15},{4,14},{1,13},{1,11},{2,10},{2,9},{4,7},{5,7}});
        line({{5,11},{11,5}}); break;
    case ToolIcon::unicodeSymbol:
        line({{2,13},{6,13}});
        curve({{6,13},{6,11},{3,10},{3,7},{3,1},{13,1},{13,7},{13,10},{10,11},{10,13}});
        line({{10,13},{14,13}}); break;
    case ToolIcon::textStrikethrough:
        curve({{12,3},{9,0},{4,1},{4,5},{4,8},{12,7},{12,11},{12,15},{6,15},{3,12}});
        line({{2,8},{14,8}}); break;
    case ToolIcon::textSuperscript:
    case ToolIcon::textSubscript: {
        line({{2,5},{9,13}});
        line({{9,5},{2,13}});
        const int top = icon == ToolIcon::textSuperscript ? 0 : 8;
        line({{11,top+2},{12,top+1},{15,top+1},{15,top+3},{11,top+6},{11,top+7},{15,top+7}});
        break;
    }
    case ToolIcon::bulletList:
    case ToolIcon::numberedList:
        for (int y : {3,8,13}) line({{7,y},{15,y}});
        if (icon == ToolIcon::bulletList) {
            box(2,2,4,4); box(2,7,4,9); box(2,12,4,14);
        } else {
            line({{2,2},{3,1},{3,5}});
            line({{1,7},{4,7},{4,8},{1,10},{4,10}});
            line({{1,12},{4,12},{3,13},{4,14},{1,15}});
        }
        break;
    case ToolIcon::shapeLine:
        line({{2,13},{14,3}}); break;
    case ToolIcon::shapeTriangle:
        line({{8,2},{14,13},{2,13},{8,2}}); break;
    case ToolIcon::shapeSquare:
        box(2,2,14,14); break;
    case ToolIcon::shapeCircle: {
        const auto a=point(2,2), b=point(15,15);
        Ellipse(dc,a.x,a.y,b.x,b.y); break;
    }
    case ToolIcon::shapeTool: {
        line({{7,11},{2,11},{2,2},{11,2},{11,7}});
        const auto a=point(7,7),b=point(16,16);
        Ellipse(dc,a.x,a.y,b.x,b.y);break;
    }
    case ToolIcon::matchCase:
        line({{1,13},{4,4},{7,13}}); line({{2,10},{6,10}});
        curve({{9,8},{11,6},{14,7},{14,9}});
        line({{14,9},{14,13}});
        curve({{14,10},{12,9},{9,10},{9,12},{9,14},{12,14},{14,12}}); break;
    case ToolIcon::preview:
        box(1,3,15,13); line({{8,3},{8,13}}); line({{10,6},{13,6}}); line({{10,9},{13,9}}); break;
    case ToolIcon::extract:
    case ToolIcon::extractSelection:
        line({{2,10},{3,14},{13,14},{14,10}}); line({{8,2},{8,11}}); line({{5,8},{8,11},{11,8}});
        if (icon == ToolIcon::extractSelection) box(12,2,15,5);
        break;
    case ToolIcon::archive:
        line({{1,5},{8,2},{15,5},{8,8},{1,5}}); line({{1,8},{8,11},{15,8}});
        line({{1,11},{8,14},{15,11}}); break;
    case ToolIcon::up:
        line({{8,14},{8,3}}); line({{4,7},{8,3},{12,7}}); break;
    case ToolIcon::columns:
        box(1,3,15,13); line({{1,6},{15,6}}); line({{6,6},{6,13}}); line({{10,6},{10,13}}); break;
    case ToolIcon::tiles:
        box(2,2,7,7); box(9,2,14,7); box(2,9,7,14); box(9,9,14,14); break;
    case ToolIcon::previous: line({{10,3},{5,8},{10,13}}); break;
    case ToolIcon::next: line({{6,3},{11,8},{6,13}}); break;
    case ToolIcon::zoomIn:
    case ToolIcon::zoomOut:
        line({{3,8},{13,8}});
        if (icon == ToolIcon::zoomIn) line({{8,3},{8,13}});
        break;
    case ToolIcon::theme: {
        const auto a = point(1,1), b = point(15,15), top = point(8,1), bottom = point(8,15);
        Ellipse(dc, a.x, a.y, b.x, b.y);
        MoveToEx(dc, top.x, top.y, nullptr);
        LineTo(dc, bottom.x, bottom.y);
        break;
    }
    case ToolIcon::save:
        line({{2,2},{12,2},{14,4},{14,14},{2,14},{2,2}});
        box(5,2,11,7); box(5,9,12,14); break;
    case ToolIcon::saveAs:
        line({{6,14},{2,14},{2,2},{11,2},{13,4},{13,6}});
        line({{5,2},{5,6},{10,6},{10,2}});
        line({{7,12},{12,7},{15,10},{10,15},{7,15},{7,12}});
        line({{11,8},{14,11}}); break;
    case ToolIcon::wrap:
        line({{2,4},{11,4}}); curve({{11,4},{16,4},{16,11},{11,11}});
        line({{11,11},{5,11}});
        line({{8,8},{5,11},{8,14}}); break;
    case ToolIcon::highlight:
        line({{4,10},{11,3},{14,6},{7,13},{4,13},{4,10}});
        line({{2,15},{14,15}}); break;
    }
    SelectObject(dc, previousBrush);
    SelectObject(dc, previousPen);
    DeleteObject(pen);
    return true;
}

struct ToolIconBitmap {
    HBITMAP handle{};
    DWORD* pixels{};

    ~ToolIconBitmap() { if (handle) DeleteObject(handle); }

    bool resize(int size) noexcept { return resize(size, size); }

    bool resize(int width, int height) noexcept {
        if (handle) DeleteObject(handle);
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
        void* bits{};
        handle = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        pixels = static_cast<DWORD*>(bits);
        return handle != nullptr;
    }
};

struct ToolIconRaster {
    HDC dc = CreateCompatibleDC(nullptr);
    ToolIconBitmap sampled, colored;
    UINT dpi{};
    std::array<std::unique_ptr<BYTE[]>, static_cast<size_t>(ToolIcon::count)> masks;

    ~ToolIconRaster() { if (dc) DeleteDC(dc); }

    const BYTE* coverage(UINT targetDpi, ToolIcon icon, int size) noexcept {
        const auto index = static_cast<size_t>(icon);
        if (!dc || index >= masks.size()) return nullptr;
        const int stride = size * iconSamples;
        if (dpi != targetDpi) {
            if (!sampled.resize(stride) || !colored.resize(size)) { dpi = 0; return nullptr; }
            for (auto& mask : masks) mask.reset();
            dpi = targetDpi;
        }
        auto& mask = masks[index];
        if (mask) return mask.get();
        auto alpha = std::unique_ptr<BYTE[]>(new (std::nothrow) BYTE[size * size]);
        if (!alpha) return nullptr;

        // Center both diagonals on the pixel grid, including half-pixel centers.
        if (icon == ToolIcon::close) {
            const int extent = MulDiv(size, 10, 16);
            const int weight = MulDiv(size, 12, 16);
            for (int y = 0; y < size; ++y) {
                const int dy = std::abs(2*y + 1 - size);
                for (int x = 0; x < size; ++x) {
                    const int dx = std::abs(2*x + 1 - size);
                    const int distance = std::max(5*std::abs(dx-dy),10*(std::max(dx,dy)-extent));
                    alpha[y*size+x] = static_cast<BYTE>(std::clamp((weight+5-distance)*255/10,0,255));
                }
            }
            mask = std::move(alpha);
            return mask.get();
        }

        const auto previous = SelectObject(dc, sampled.handle);
        if (!previous || previous == HGDI_ERROR) return nullptr;
        std::fill_n(sampled.pixels, stride * stride, 0);
        constexpr LONG center = iconSamples / 2;
        const bool painted = paint_tool_shape(dc, dpi, icon, {center, center}, RGB(255, 255, 255), iconSamples);
        GdiFlush();
        SelectObject(dc, previous);
        if (!painted) return nullptr;

        constexpr int area = iconSamples * iconSamples;
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                const auto* sample = sampled.pixels + (y * stride + x) * iconSamples;
                unsigned sum = 0;
                for (int sy = 0; sy < iconSamples; ++sy)
                    for (int sx = 0; sx < iconSamples; ++sx) sum += sample[sy * stride + sx] & 0xff;
                alpha[y * size + x] = static_cast<BYTE>((sum + area / 2) / area);
            }
        }
        mask = std::move(alpha);
        return mask.get();
    }
};

void paint_tool_icon(HDC dc, const Context& ui, ToolIcon icon, POINT origin, COLORREF color) noexcept {
    if (icon == ToolIcon::none) return;
    const int size = ui.px(metrics::commandIcon);
    if (!ui.high_contrast() && size > 0 && size <= 64) {
        thread_local ToolIconRaster raster;
        if (const auto* alpha = raster.coverage(ui.dpi(), icon, size)) {
            for (int i = 0; i < size * size; ++i) {
                // Lift only partially covered strokes on light backgrounds.
                const DWORD coverage = alpha[i];
                const DWORD a = ui.theme()==Theme::light ?
                    coverage + (coverage * (255-coverage) + 255) / 510 : coverage;
                raster.colored.pixels[i] = (a << 24) | ((GetRValue(color) * a / 255) << 16) |
                    ((GetGValue(color) * a / 255) << 8) | (GetBValue(color) * a / 255);
            }
            const auto previous = SelectObject(raster.dc, raster.colored.handle);
            if (previous && previous != HGDI_ERROR) {
                constexpr BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                const bool drawn = AlphaBlend(dc, origin.x, origin.y, size, size, raster.dc, 0, 0, size, size, blend);
                SelectObject(raster.dc, previous);
                if (drawn) return;
            }
        }
    }
    paint_tool_shape(dc, ui.dpi(), icon, origin, color);
}

constexpr unsigned toolLabelBits = 4;
constexpr wchar_t toolHotProperty[] = L"FW3.Core.ToolHot";
constexpr wchar_t deviceTileToggleProperty[] = L"FW3.Core.DeviceTileToggle";
constexpr wchar_t toolActiveProperty[] = L"FW3.Core.ToolActive";
constexpr wchar_t toolSwatchProperty[] = L"FW3.Core.ToolSwatch";
constexpr wchar_t toolFieldProperty[] = L"FW3.Core.ToolField";
constexpr wchar_t toolButtonProperty[] = L"FW3.Core.ToolButton";
constexpr wchar_t tooltipsProperty[] = L"FW3.Core.Tooltips";

// Only valid during synchronous command dispatch. Nested commands restore their caller.
thread_local HWND commandButton{};

LRESULT CALLBACK tool_button_parent_proc(HWND parent, UINT message, WPARAM wp, LPARAM lp,
                                         UINT_PTR id, DWORD_PTR) noexcept {
    if (message == WM_COMMAND && lp && HIWORD(wp) == BN_CLICKED) {
        const auto button = reinterpret_cast<HWND>(lp);
        const auto previous = std::exchange(commandButton,GetPropW(button,toolButtonProperty) ? button : nullptr);
        const auto result = DefSubclassProc(parent,message,wp,lp);
        commandButton = previous;
        return result;
    }
    if (message == WM_NOTIFY && lp) {
        const auto& header = *reinterpret_cast<const NMHDR*>(lp);
        if (header.code == NM_CUSTOMDRAW && GetPropW(header.hwndFrom, toolButtonProperty)) {
            const auto& draw = *reinterpret_cast<const NMCUSTOMDRAW*>(lp);
            if (draw.dwDrawStage == CDDS_PREERASE || draw.dwDrawStage == CDDS_PREPAINT) {
                // Native BUTTON state changes can draw synchronously outside WM_PAINT.
                // Queue the Core painter and suppress the native background and glyph.
                InvalidateRect(header.hwndFrom, nullptr, FALSE);
                return CDRF_SKIPDEFAULT;
            }
        }
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(parent, tool_button_parent_proc, id);
    }
    return DefSubclassProc(parent, message, wp, lp);
}

COLORREF toolbar_field_background(const Context& ui, bool active) noexcept {
    const auto& c=ui.colors();
    if(active) return ui.high_contrast()?c.accent:c.pressed;
    return ui.theme()==Theme::dark?c.canvas:c.surface;
}

COLORREF toolbar_field_text(const Context& ui, bool enabled, bool active, COLORREF normal) noexcept {
    const auto& c=ui.colors();
    return !enabled?c.disabledText:active&&ui.high_contrast()?c.onAccent:normal;
}

double edge_coverage(double distance, double radius) noexcept {
    return std::clamp(radius + 0.5 - distance, 0.0, 1.0);
}

void paint_rounded_frame(HDC dc, RECT area, COLORREF face, COLORREF edge, int radius, int stroke) noexcept {
    if (IsRectEmpty(&area)) return;
    radius = std::min({radius, static_cast<int>(area.right - area.left) / 2,
                      static_cast<int>(area.bottom - area.top) / 2});
    struct CornerRaster {
        HDC dc = CreateCompatibleDC(nullptr);
        ~CornerRaster() { if (dc) DeleteDC(dc); }
    };
    // Keep the common faces resident. A cache hit only reads the DIB, so no GDI flush is needed.
    struct Entry {
        ToolIconBitmap bitmap;
        int stride{};
        int radius{}, stroke{};
        COLORREF edge{}, face{};
    };
    if (radius < std::max(1,stroke) || radius > 64) {
        fill_rounded(dc,area,edge,radius);
        InflateRect(&area,-stroke,-stroke);
        fill_rounded(dc,area,face,std::max(0,radius-stroke));
        return;
    }
    thread_local CornerRaster source;
    thread_local Entry cache[8];
    thread_local unsigned next{};
    auto* match = std::find_if(std::begin(cache),std::end(cache),[&](const Entry& item) {
        return item.radius == radius && item.stroke == stroke && item.edge == edge && item.face == face;
    });
    const bool cached = match != std::end(cache);
    auto& raster = cached ? *match : cache[next++ % std::size(cache)];
    if (!cached) {
        if (raster.radius) GdiFlush();
        raster.radius = 0;
    }
    if (source.dc) {
        if (raster.stride < 2 * radius)
            raster.stride = raster.bitmap.resize(2 * radius) ? 2 * radius : 0;
        if (raster.stride) {
            const auto previous = SelectObject(source.dc, raster.bitmap.handle);
            if (previous && previous != HGDI_ERROR) {
                if (!cached) {
                    raster.radius = radius;
                    raster.stroke = stroke;
                    raster.face = face;
                    raster.edge = edge;
                    for (int y = 0; y < radius; ++y) {
                        for (int x = 0; x < radius; ++x) {
                            const auto dx = radius - x - 0.5, dy = radius - y - 0.5;
                            const auto distance = std::sqrt(dx * dx + dy * dy);
                            const auto outer = edge_coverage(distance, radius);
                            const auto inner = edge_coverage(distance, radius - stroke);
                            const auto channel = [&](unsigned border, unsigned fill) {
                                return static_cast<DWORD>(border * (outer - inner) + fill * inner + 0.5);
                            };
                            const auto pixel = (static_cast<DWORD>(outer * 255 + 0.5) << 24) |
                                (channel(GetRValue(edge), GetRValue(face)) << 16) |
                                (channel(GetGValue(edge), GetGValue(face)) << 8) |
                                channel(GetBValue(edge), GetBValue(face));
                            const auto right = 2 * radius - 1 - x, bottom = 2 * radius - 1 - y;
                            raster.bitmap.pixels[y * raster.stride + x] = pixel;
                            raster.bitmap.pixels[y * raster.stride + right] = pixel;
                            raster.bitmap.pixels[bottom * raster.stride + x] = pixel;
                            raster.bitmap.pixels[bottom * raster.stride + right] = pixel;
                        }
                    }
                }
                constexpr BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                const auto corner = [&](LONG x, LONG y, int srcX, int srcY) {
                    return AlphaBlend(dc, x, y, radius, radius, source.dc, srcX, srcY, radius, radius, blend);
                };
                const auto right = area.right - radius, bottom = area.bottom - radius;
                const bool drawn = corner(area.left, area.top, 0, 0) && corner(right, area.top, radius, 0) &&
                    corner(area.left, bottom, 0, radius) && corner(right, bottom, radius, radius);
                SelectObject(source.dc, previous);
                if (drawn) {
                    // The corners cover the arcs. Solid spans meet them on pixel-aligned tangents.
                    const auto left = area.left + radius, top = area.top + radius;
                    fill(dc, {left, area.top, right, area.top + stroke}, edge);
                    fill(dc, {left, area.bottom - stroke, right, area.bottom}, edge);
                    fill(dc, {area.left, top, area.left + stroke, bottom}, edge);
                    fill(dc, {area.right - stroke, top, area.right, bottom}, edge);
                    fill(dc, {left, area.top + stroke, right, top}, face);
                    fill(dc, {left, bottom, right, area.bottom - stroke}, face);
                    fill(dc, {area.left + stroke, top, area.right - stroke, bottom}, face);
                    return;
                }
            }
        }
    }
    fill_rounded(dc, area, edge, radius);
    InflateRect(&area, -stroke, -stroke);
    fill_rounded(dc, area, face, std::max(0, radius - stroke));
}

void paint_device_tile_row_face(HDC dc, RECT area, const Context& ui, COLORREF face, COLORREF edge) noexcept {
    const int radius = ui.high_contrast() ? 0 : ui.px(metrics::controlCorner);
    paint_rounded_frame(dc, area, face, edge, radius, ui.px(1));
}

void paint_toggle_track(HDC dc, RECT area, COLORREF track, COLORREF edge, COLORREF marker,
                        int stroke, int dot, int inset, bool checked) noexcept {
    struct Raster {
        HDC dc = CreateCompatibleDC(nullptr);
        ToolIconBitmap bitmap;
        int width{}, height{};
        int stroke{}, dot{}, left{};
        COLORREF track{}, edge{}, marker{};
        ~Raster() { if (dc) DeleteDC(dc); }
    };
    thread_local Raster states[2];
    auto& raster = states[checked ? 1 : 0];
    const int width = area.right - area.left, height = area.bottom - area.top;
    if (width <= 0 || height <= 0) return;
    const int left = checked ? width - inset - dot : inset;
    const auto radius = height / 2.0;
    const bool cached = raster.width == width && raster.height == height && raster.stroke == stroke &&
        raster.dot == dot && raster.left == left && raster.track == track && raster.edge == edge && raster.marker == marker;
    if (!cached && raster.bitmap.handle) GdiFlush();
    if (raster.width != width || raster.height != height) {
        const bool resized = raster.bitmap.resize(width, height);
        raster.width = resized ? width : 0;
        raster.height = resized ? height : 0;
    }
    if (raster.dc && raster.bitmap.handle && !cached) {
        raster.stroke = stroke;
        raster.dot = dot;
        raster.left = left;
        raster.track = track;
        raster.edge = edge;
        raster.marker = marker;
        for (int y = 0; y < height; ++y) {
            const double dy = y + 0.5 - radius;
            for (int x = 0; x < width; ++x) {
                const double center = x + 0.5;
                const double dx = center - std::clamp(center, radius, width - radius);
                const double distance = std::sqrt(dx * dx + dy * dy);
                const auto outer = edge_coverage(distance, radius);
                const auto inside = edge_coverage(distance, radius - stroke);
                const auto thumbX = center - (left + dot / 2.0);
                const auto thumb = std::min(inside, edge_coverage(std::sqrt(thumbX * thumbX + dy * dy), dot / 2.0));
                const auto channel = [&](unsigned border, unsigned fill, unsigned knob) {
                    return static_cast<DWORD>(border * (outer - inside) + fill * (inside - thumb) + knob * thumb + 0.5);
                };
                raster.bitmap.pixels[y * width + x] = (static_cast<DWORD>(outer * 255 + 0.5) << 24) |
                    (channel(GetRValue(edge), GetRValue(track), GetRValue(marker)) << 16) |
                    (channel(GetGValue(edge), GetGValue(track), GetGValue(marker)) << 8) |
                    channel(GetBValue(edge), GetBValue(track), GetBValue(marker));
            }
        }
    }
    if (raster.dc && raster.bitmap.handle) {
        const auto previous = SelectObject(raster.dc, raster.bitmap.handle);
        if (previous && previous != HGDI_ERROR) {
            constexpr BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
            const auto drawn = AlphaBlend(dc, area.left, area.top, width, height, raster.dc, 0, 0, width, height, blend);
            SelectObject(raster.dc, previous);
            if (drawn) return;
        }
    }
    fill_rounded(dc, area, edge, height / 2);
    auto inside = area;
    InflateRect(&inside, -stroke, -stroke);
    fill_rounded(dc, inside, track, height / 2 - stroke);
    const auto top = area.top + (height - dot) / 2;
    fill_rounded(dc, {area.left + left, top, area.left + left + dot, top + dot}, marker, (dot + 1) / 2);
}

constexpr wchar_t barMotionProperty[] = L"FW3.Core.BarMotion";
constexpr wchar_t barVisibleProperty[] = L"FW3.Core.BarVisible";
constexpr DWORD barDuration = 150;

bool has_bar(ToolLabel label) noexcept {
    return label == ToolLabel::segment || label == ToolLabel::navigation;
}

ToolLabel button_label(HWND button) noexcept {
    const auto tag = reinterpret_cast<UINT_PTR>(GetPropW(button,toolButtonProperty));
    return tag ? static_cast<ToolLabel>((tag-1) & ((1u << toolLabelBits)-1)) : ToolLabel::besideIcon;
}

struct BarMotion : detail::BarSlide {
    struct Part { HWND button; RECT bounds; };
    std::vector<Part> parts;
    HWND target{};
    bool vertical{};
    int strip{};

    void repaint(const RECT* previous = nullptr) const noexcept {
        for (const auto& part : parts) {
            RECT overlap{};
            if (previous && !IntersectRect(&overlap,&part.bounds,previous) && !IntersectRect(&overlap,&part.bounds,&current))
                continue;
            RECT r{0,0,part.bounds.right-part.bounds.left,part.bounds.bottom-part.bounds.top};
            if (vertical) r.right = strip;
            else r.top = r.bottom-strip;
            InvalidateRect(part.button,&r,FALSE);
        }
    }
};

BarMotion* bar_motion(HWND hwnd) noexcept {
    return static_cast<BarMotion*>(GetPropW(hwnd,barMotionProperty));
}

void stop_bar(HWND hwnd) noexcept {
    if (auto* motion = bar_motion(hwnd)) {
        for (const auto& part : motion->parts) RemovePropW(part.button,barMotionProperty);
        motion->repaint();
        delete motion;
    }
}

// A row of independently painted buttons shares one frame request. Work in parent
// coordinates so a change in window position cannot displace the indicator.
void slide_bar(HWND target, ToolLabel label, const Context& ui) noexcept try {
    if (!has_bar(label) || !IsWindowVisible(target)) return;
    const auto* running = bar_motion(target);
    if (running && running->target == target) return;
    if (ui.high_contrast() || !client_motion_enabled()) {
        stop_bar(target);
        return;
    }
    const HWND parent = GetParent(target);
    const bool vertical = label == ToolLabel::navigation;
    auto bounds = [parent](HWND child) {
        RECT r{};
        GetClientRect(child,&r);
        MapWindowPoints(child,parent,reinterpret_cast<POINT*>(&r),2);
        return r;
    };
    const auto to = bounds(target);
    if (IsRectEmpty(&to)) return;
    auto motion = std::make_unique<BarMotion>();
    auto& parts = motion->parts;
    for (HWND h = GetWindow(parent,GW_CHILD); h; h = GetWindow(h,GW_HWNDNEXT)) {
        if (button_label(h) != label || !IsWindowVisible(h)) continue;
        const auto r = bounds(h);
        if (!IsRectEmpty(&r) && (vertical ? r.left == to.left : r.bottom == to.bottom))
            parts.push_back({h,r});
    }
    const auto start = [vertical](RECT r) { return vertical ? r.top : r.left; };
    const auto end = [vertical](RECT r) { return vertical ? r.bottom : r.right; };
    std::sort(parts.begin(),parts.end(),[&](const auto& a,const auto& b) {
        return start(a.bounds) < start(b.bounds);
    });
    // Keep separate command groups on the same row independent.
    auto first = std::find_if(parts.begin(),parts.end(),[target](const auto& p){ return p.button == target; });
    if (first == parts.end()) return;
    auto last = first+1;
    const auto adjacent = [&](RECT a,RECT b) {
        const auto gap = start(b)-end(a);
        return gap >= 0 && gap <= ui.px(space::sm);
    };
    while (first != parts.begin() && adjacent((first-1)->bounds,first->bounds)) --first;
    while (last != parts.end() && adjacent((last-1)->bounds,last->bounds)) ++last;
    const auto offset = first-parts.begin();
    parts.erase(last,parts.end());
    parts.erase(parts.begin(),parts.begin()+offset);
    RECT from{};
    if (running) from = running->current;
    else {
        for (const auto& part : parts) {
            if (part.button != target && GetPropW(part.button,barVisibleProperty)) {
                from = part.bounds;
                break;
            }
        }
    }
    if (IsRectEmpty(&from)) return;
    for (const auto& part : parts) {
        stop_bar(part.button);
        RemovePropW(part.button,barVisibleProperty);
    }
    motion->vertical = vertical;
    motion->strip = ui.px(vertical ? 9 : metrics::activeBarHeight);
    motion->target = target;
    if (!motion->start(target,from,to)) return;
    for (const auto& part : parts) {
        if (!SetPropW(part.button,barMotionProperty,motion.get())) {
            for (const auto& p : parts) RemovePropW(p.button,barMotionProperty);
            return;
        }
    }
    motion->repaint();
    motion.release();
} catch (...) {
    stop_bar(target);
}

void paint_bar(HWND hwnd, HDC dc, const Context& ui, RECT area, bool vertical, bool checked, bool enabled) noexcept {
    RECT strip = vertical ? RECT{ui.px(3),area.top,ui.px(6),area.bottom} :
        detail::active_bar(ui,area);
    if (const auto* motion = bar_motion(hwnd)) {
        POINT origin{};
        MapWindowPoints(hwnd,GetParent(hwnd),&origin,1);
        auto r = motion->current;
        OffsetRect(&r,-origin.x,-origin.y);
        if (!IntersectRect(&strip,&strip,&r)) return;
    } else if (!checked) return;
    const auto& c = ui.colors();
    fill(dc,strip,vertical ? c.focus : enabled ? c.accent : c.disabledText);
}

bool hides_caption(ToolLabel label) noexcept {
    return label == ToolLabel::iconOnly || label == ToolLabel::outlinedIcon ||
           label == ToolLabel::iconMenu || label == ToolLabel::colorMenu ||
           label == ToolLabel::colorChip || label == ToolLabel::colorIcon || label == ToolLabel::gridCell;
}

void paint_tool_button(HWND control, HDC dc, const Context& ui, ToolIcon icon, ToolLabel label) noexcept {
    RECT area{};
    GetClientRect(control, &area);
    const auto& c = ui.colors();
    const auto state = SendMessageW(control, BM_GETSTATE, 0, 0);
    const bool enabled = IsWindowEnabled(control) != FALSE;
    const bool hot = enabled && GetPropW(control, toolHotProperty);
    const bool down = enabled && (state & BST_PUSHED);
    const bool checked = GetPropW(control, toolActiveProperty) ||
                         SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED;
    const bool field=GetPropW(control,toolFieldProperty)!=nullptr;
    const bool focused=enabled&&GetFocus()==control;
    const bool toggle = label == ToolLabel::toggle;
    const bool tileToggle = toggle && GetPropW(control, deviceTileToggleProperty);
    const int toggleWidth = tileToggle ? 28 : 23;
    const bool swatchMenu=label==ToolLabel::colorMenu;
    const bool chipOnly=label==ToolLabel::colorChip;
    const bool colorIcon=label==ToolLabel::colorIcon;
    const bool swatch=label==ToolLabel::colorSegment||swatchMenu||chipOnly;
    const bool gridCell = label == ToolLabel::gridCell;
    const bool navigation = label == ToolLabel::navigation;
    const int navigationInset = navigation ? ui.px(9) : 0;
    const bool detachedActiveBar = label == ToolLabel::segment;
    const bool segment = detachedActiveBar || swatch || gridCell;
    const bool active=enabled&&(down||(!toggle&&checked)||(field&&focused));
    const auto foreground=toolbar_field_text(ui,enabled,field?active:checked,c.text);
    if (tileToggle) {
        fill(dc, area, c.surface);
        paint_device_tile_row_face(dc, area, ui, down ? c.pressed : hot ? c.hover : c.surface,
                                   focused ? c.focus : soft_outline(ui, c.surface, c.border, 76));
    } else if(field) {
        if(hot&&!active&&!ui.high_contrast()) fill(dc,area,c.hover);
        else fill(dc,area,toolbar_field_background(ui,active));
    } else {
        const bool outlined = label == ToolLabel::outlined;
        const auto body = checked&&enabled&&ui.high_contrast() ? c.accent : active ? c.pressed : hot ? c.hover :
            outlined&&enabled ? c.hover : c.subtle;
        const bool framed = ((!toggle&&checked)||hot||down||segment||outlined||label==ToolLabel::outlinedIcon)&&(!toggle||down);
        const auto edge = checked&&enabled ? c.focus : outlined&&!enabled ? c.line : c.border;
        const auto outline = framed ? soft_outline(ui,body,edge,gridCell ? 100 : checked&&enabled ? 40 : 54) : body;
        if (detachedActiveBar) {
            const auto bar = detail::active_bar(ui,area);
            area = detail::tab_face(ui,area);
            fill(dc, {area.left, area.bottom, area.right, bar.bottom}, c.subtle);
            paint_bar(control,dc,ui,bar,false,checked,enabled);
        }
        auto face = area;
        face.left += navigationInset;
        if (navigation) fill(dc,area,c.surface);
        fill(dc,face,c.subtle);
        if (body != c.subtle || outline != c.subtle) paint_control_face(dc,face,ui,body,outline,gridCell);
        if (navigation) {
            paint_bar(control,dc,ui,area,true,checked,enabled);
        } else if (checked && enabled && !toggle && !gridCell && !detachedActiveBar && !ui.high_contrast()) {
            const LONG center = (area.left + area.right) / 2;
            const LONG half = std::min(LONG(ui.px(5)), (area.right - area.left) / 3);
            const int bottom = ui.px(2), height = ui.px(2);
            if (area.right - area.left >= ui.px(18) && area.bottom - area.top >= ui.px(metrics::compactToolbarControl))
                fill_rounded(dc,{center-half,area.bottom-bottom-height,center+half,area.bottom-bottom},c.focus,height/2);
        }
    }

    const bool iconOnly = hides_caption(label);
    const int size = ui.px(metrics::commandIcon);
    const bool iconMenuArrow=label==ToolLabel::iconMenu&&area.right>=size+ui.px(8);
    const LONG x = iconOnly ? std::max(0L,(area.right-size-ui.px(iconMenuArrow?10:0))/2) :
        ui.px(field?6:space::xs)+navigationInset;
    if (toggle) {
        const int width = ui.px(toggleWidth), height = ui.px(tileToggle ? 16 : 13), dot = ui.px(tileToggle ? 9 : 7);
        const LONG y = (area.bottom - height) / 2;
        const LONG start = tileToggle ? area.right - ui.px(space::sm) - width : x;
        const bool contrastField = field && ui.high_contrast();
        const auto track = contrastField ? (active ? c.onAccent : foreground) :
            checked && enabled ? c.accent : c.surface;
        const auto marker = contrastField ? (active ? c.accent : toolbar_field_background(ui, false)) :
            checked && enabled ? c.onAccent : enabled ? c.muted : c.disabledText;
        const auto edge = checked && enabled ? c.accent : c.border;
        paint_toggle_track(dc, {start, y, start + width, y + height}, track, edge, marker,
                           contrastField ? 0 : ui.px(1), dot, ui.px(3), checked);
    } else if(swatch) {
        const int chip=ui.px(swatchMenu||chipOnly?14:12),top=(area.bottom-chip)/2;
        const LONG left=chipOnly?(area.right-chip)/2:swatchMenu?ui.px(6):x+ui.px(3);
        const LONG right=swatchMenu?std::max(left,area.right-ui.px(17)):left+chip;
        paint_color_swatch(dc,{left,top,right,top+chip},ui,
            DWORD(reinterpret_cast<UINT_PTR>(GetPropW(control,toolSwatchProperty))));
    } else if (colorIcon) {
        const LONG y = std::max(0L,(area.bottom-size-ui.px(4))/2);
        paint_tool_icon(dc,ui,icon,{x,y},foreground);
        if (enabled) paint_color_swatch(dc,{x,y+size,x+size,y+size+ui.px(4)},ui,
            DWORD(reinterpret_cast<UINT_PTR>(GetPropW(control,toolSwatchProperty))));
    } else if (!segment) paint_tool_icon(dc, ui, icon, {x, (area.bottom - size) / 2}, foreground);
    const auto uiState = SendMessageW(control, WM_QUERYUISTATE, 0, 0);
    if (!iconOnly) {
        wchar_t caption[256]{};
        GetWindowTextW(control, caption, static_cast<int>(std::size(caption)));
        const UINT mnemonic = (uiState & UISF_HIDEACCEL) ? DT_HIDEPREFIX : 0;
        const LONG right = area.right - ui.px(tileToggle ? toggleWidth + 2 * space::sm : label == ToolLabel::menu ? 15 : space::xs);
        const int graphicWidth = toggle ? toggleWidth
            : swatch || icon != ToolIcon::none ? metrics::commandIcon : 0;
        const LONG left = tileToggle ? ui.px(space::sm) : segment && !swatch ? ui.px(space::xs) :
            x + (graphicWidth ? ui.px(graphicWidth) + ui.px(space::xs) : 0);
        const int labelOffset = navigation ? ui.px(1) : 0;
        ui.text(dc, {left, labelOffset, right, area.bottom+labelOffset}, caption, Type::body,
                toggle && enabled && !field ? c.text : foreground,
                mnemonic | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | (segment&&!swatch ? DT_CENTER : 0));
    }
    if (label == ToolLabel::menu || swatchMenu || iconMenuArrow) {
        const LONG center=iconMenuArrow?
            std::clamp(x+size+ui.px(3),area.right-ui.px(8),area.right-ui.px(5)):
            area.right-ui.px(8);
        paint_chevron(dc,ui,{center,area.bottom/2},foreground);
    }
    if (!field && !tileToggle && enabled && (state & BST_FOCUS) && !(uiState & UISF_HIDEFOCUS)) {
        area.left += navigationInset;
        InflateRect(&area, -ui.px(2), -ui.px(2));
        frame(dc, area, checked && ui.high_contrast() ? c.onAccent : c.focus, ui.px(1));
    }
}

LRESULT CALLBACK tool_button_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
                                   UINT_PTR id, DWORD_PTR ref) noexcept {
    const auto& ui = *reinterpret_cast<const Context*>(ref);
    const auto icon = static_cast<ToolIcon>(id >> toolLabelBits);
    const auto label = static_cast<ToolLabel>(id & ((1 << toolLabelBits) - 1));
    if (has_bar(label)) {
        if (message >= 0xc000 && message == frame_message()) {
            auto* motion = bar_motion(hwnd);
            if (!motion || motion->target != hwnd || motion->frameToken != wp) return 0;
            const auto previous = motion->current;
            if (!motion->advance(hwnd,lp)) stop_bar(hwnd);
            else if (!EqualRect(&previous,&motion->current)) motion->repaint(&previous);
            return 0;
        }
        if (message == WM_NCDESTROY || message == WM_THEMECHANGED || message == WM_SIZE ||
            message == WM_MOVE || (message == WM_SHOWWINDOW && !wp)) {
            stop_bar(hwnd);
            RemovePropW(hwnd,barVisibleProperty);
        }
    }
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(hwnd, &paint);
        RECT area{};
        GetClientRect(hwnd,&area);
        if (!IsRectEmpty(&paint.rcPaint) && !IsRectEmpty(&area)) {
            thread_local detail::PaintBuffer buffer;
            const bool vertical = label == ToolLabel::navigation;
            const bool stripOnly = has_bar(label) && bar_motion(hwnd) &&
                (vertical ? paint.rcPaint.right <= ui.px(9) :
                            paint.rcPaint.top >= area.bottom-ui.px(metrics::activeBarHeight));
            buffer.draw(dc,paint.rcPaint,[&](HDC target) {
                if (!stripOnly) {
                    paint_tool_button(hwnd,target,ui,icon,label);
                    return;
                }
                const auto& c = ui.colors();
                fill(target,paint.rcPaint,vertical ? c.surface : c.subtle);
                paint_bar(hwnd,target,ui,area,vertical,false,IsWindowEnabled(hwnd) != FALSE);
            });
            if (has_bar(label) && !stripOnly) {
                if (GetPropW(hwnd,toolActiveProperty) || SendMessageW(hwnd,BM_GETCHECK,0,0) == BST_CHECKED)
                    SetPropW(hwnd,barVisibleProperty,reinterpret_cast<HANDLE>(1));
                else RemovePropW(hwnd,barVisibleProperty);
            }
        }
        EndPaint(hwnd, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        paint_tool_button(hwnd, reinterpret_cast<HDC>(wp), ui, icon, label);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SETTEXT: case WM_SETFONT:
    case WM_ENABLE: case WM_SETFOCUS: case WM_KILLFOCUS:
    case BM_SETSTATE: case BM_SETCHECK: case BM_SETSTYLE:
    case WM_UPDATEUISTATE: case WM_THEMECHANGED: case WM_SYSCOLORCHANGE: {
        if (message == WM_ENABLE && !wp) RemovePropW(hwnd,toolHotProperty);
        if (message == BM_SETCHECK && SendMessageW(hwnd, BM_GETCHECK, 0, 0) == LRESULT(wp)) return 0;
        if (message == BM_SETSTATE && bool(SendMessageW(hwnd, BM_GETSTATE, 0, 0) & BST_PUSHED) == bool(wp))
            return 0;
        if (message == WM_SETTEXT) {
            wchar_t caption[256]{};
            const auto length = GetWindowTextW(hwnd, caption, static_cast<int>(std::size(caption)));
            const auto* next = lp ? reinterpret_cast<const wchar_t*>(lp) : L"";
            if (length < static_cast<int>(std::size(caption)) - 1 && std::wcscmp(caption, next) == 0)
                return TRUE;
        }
        const auto result = apply_control_state(hwnd,message,wp,lp);
        if (message == BM_SETCHECK && wp == BST_CHECKED && has_bar(label) && IsWindow(hwnd) &&
            SendMessageW(hwnd,BM_GETCHECK,0,0) == BST_CHECKED) slide_bar(hwnd,label,ui);
        return result;
    }
    case WM_GETDLGCODE:
        if (lp) {
            const auto& key = *reinterpret_cast<const MSG*>(lp);
            if (key.message == WM_KEYDOWN && key.wParam == VK_RETURN)
                return DefSubclassProc(hwnd, message, wp, lp) | DLGC_WANTMESSAGE;
        }
        break;
    case WM_KEYDOWN:
        if (wp == VK_RETURN) {
            if (!(lp & (1L << 30))) SendMessageW(hwnd, BM_CLICK, 0, 0);
            return 0;
        }
        break;
    case WM_MOUSEMOVE: {
        if (GetCapture() != hwnd && GetPropW(hwnd,toolHotProperty)) break;
        RECT client{};
        GetClientRect(hwnd,&client);
        if (!PtInRect(&client,{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}) || !IsWindowEnabled(hwnd)) {
            if (RemovePropW(hwnd, toolHotProperty)) InvalidateRect(hwnd,nullptr,FALSE);
        } else if (!GetPropW(hwnd, toolHotProperty)) {
            TRACKMOUSEEVENT request{sizeof(request), TME_LEAVE, hwnd, 0};
            if (TrackMouseEvent(&request)) SetPropW(hwnd, toolHotProperty, reinterpret_cast<HANDLE>(1));
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        break;
    }
    case WM_SHOWWINDOW:
        if (wp) break;
        [[fallthrough]];
    case WM_CANCELMODE:
    case WM_MOUSELEAVE:
        if (RemovePropW(hwnd, toolHotProperty)) InvalidateRect(hwnd, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemovePropW(hwnd, toolHotProperty);
        RemovePropW(hwnd, toolActiveProperty);
        RemovePropW(hwnd, toolSwatchProperty);
        RemovePropW(hwnd, toolFieldProperty);
        RemovePropW(hwnd, deviceTileToggleProperty);
        RemovePropW(hwnd, toolButtonProperty);
        RemoveWindowSubclass(hwnd, tool_button_proc, id);
        break;
    }
    const auto result = DefSubclassProc(hwnd, message, wp, lp);
    switch (message) {
    case WM_KEYUP: case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        InvalidateRect(hwnd, nullptr, FALSE);
        break;
    }
    return result;
}

LRESULT draw_header(const Context& ui, NMCUSTOMDRAW& view) noexcept {
    const auto& c = ui.colors();
    if (view.dwDrawStage == CDDS_PREPAINT) {
        RECT area{};
        GetClientRect(view.hdr.hwndFrom, &area);
        fill(view.hdc, area, c.subtle);
        return CDRF_NOTIFYITEMDRAW | CDRF_NOTIFYPOSTPAINT;
    }
    if (view.dwDrawStage == CDDS_POSTPAINT) {
        RECT area{};
        GetClientRect(view.hdr.hwndFrom, &area);
        const int count = Header_GetItemCount(view.hdr.hwndFrom);
        const int stroke = ui.px(1), inset = ui.px(5);
        LONG lastRight = area.left;
        for (int i = 0; i < count; ++i) {
            RECT column{};
            if (!Header_GetItemRect(view.hdr.hwndFrom, i, &column) || IsRectEmpty(&column)) continue;
            lastRight = std::max(lastRight, column.right);
            if (column.right > area.left && column.right <= area.right)
                fill(view.hdc, {std::max(column.left, column.right - stroke), column.top + inset,
                                column.right, column.bottom - inset}, c.border);
        }
        area.left = lastRight;
        if (area.left < area.right) {
            fill(view.hdc, area, c.subtle);
            fill(view.hdc, {area.left, area.bottom - ui.px(1), area.right, area.bottom}, c.line);
        }
        return CDRF_DODEFAULT;
    }
    if (view.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;

    wchar_t name[256]{};
    HDITEMW item{};
    item.mask = HDI_TEXT | HDI_FORMAT;
    item.pszText = name;
    item.cchTextMax = static_cast<int>(sizeof(name) / sizeof(*name));
    if (!Header_GetItem(view.hdr.hwndFrom, static_cast<int>(view.dwItemSpec), &item) ||
        (item.fmt & (HDF_BITMAP | HDF_IMAGE | HDF_OWNERDRAW))) return CDRF_DODEFAULT;

    const bool sorted = (item.fmt & (HDF_SORTUP | HDF_SORTDOWN)) != 0;
    const bool hot = (view.uItemState & CDIS_HOT) != 0;
    const auto background = (view.uItemState & CDIS_SELECTED) ? c.pressed : hot ? c.hover :
        sorted ? c.filterBand : c.subtle;
    auto area = view.rc;
    fill(view.hdc, area, background);
    fill(view.hdc, {area.left, area.bottom - ui.px(1), area.right, area.bottom}, c.line);
    area.left += ui.px(space::sm);
    area.right -= ui.px(space::sm);
    if (sorted && area.right - area.left >= ui.px(12)) {
        const bool up = (item.fmt & HDF_SORTUP) != 0;
        paint_chevron(view.hdc,ui,{area.right-ui.px(4),(area.top+area.bottom)/2},c.focus,up);
        area.right -= ui.px(space::md);
    }
    UINT align = DT_LEFT;
    if ((item.fmt & HDF_JUSTIFYMASK) == HDF_RIGHT) align = DT_RIGHT;
    if ((item.fmt & HDF_JUSTIFYMASK) == HDF_CENTER) align = DT_CENTER;
    ui.text(view.hdc, area, name, Type::strong, sorted || hot ? c.text : c.muted,
            align | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
    return CDRF_SKIPDEFAULT;
}

// The native control owns the range, page, keyboard and wheel behavior. The
// layered child owns only the thumb and its wider pointer target.
struct ScrollbarView {
    bool vertical;
    HWND window{}, target{};
    const Context* ui{};
    RECT bounds{};
    int start{}, length{}, travel{}, grab = -1;
    bool hot{}, standalone{};
    COLORREF color{};
    BYTE opacity{};
    int thickness{};
};

struct ListStyle {
    const Context* ui;
    bool report;
    ScrollbarView vertical{true};
    ScrollbarView horizontal{false};
    int pressedGroup = -1;
    bool sizeGroupHeaders = false;
    HIMAGELIST groupHeaderImages = nullptr;
    bool richEdit = false;
    int alertColumn = -1;
    bool updating{};
    bool contrast{};
};

struct ScrollCommand { HWND target; int bar, position; };
thread_local ScrollCommand scrollCommand{};

int scroll_axis(const ScrollbarView& view) noexcept {
    return view.standalone ? SB_CTL : view.vertical ? SB_VERT : SB_HORZ;
}

long long scroll_span(const SCROLLINFO& range) noexcept {
    return static_cast<long long>(range.nMax) - range.nMin - (range.nPage ? range.nPage - 1 : 0);
}

// One reusable narrow pixel buffer per axis. The almost transparent track accepts
// pointer input even where the thumb is only four logical pixels wide.
bool render_scrollbar(const ScrollbarView& view, HDC print = nullptr, POINT origin = {}) noexcept {
    struct Surface {
        HDC dc = CreateCompatibleDC(nullptr);
        ToolIconBitmap bitmap;
        int width{}, height{};
        ~Surface() { if (dc) DeleteDC(dc); }
    };
    thread_local Surface surfaces[2];
    auto& surface = surfaces[view.vertical];
    auto& bitmap = surface.bitmap;
    const int w = view.bounds.right-view.bounds.left, h = view.bounds.bottom-view.bounds.top;
    if (!surface.dc || w <= 0 || h <= 0) return false;
    if (!bitmap.handle || w > surface.width || h > surface.height) {
        surface.width = (w+15)&~15;
        surface.height = (h+15)&~15;
        if (!bitmap.resize(surface.width,surface.height)) return false;
    }
    const int across = view.vertical ? w : h;
    const int width = std::min({view.thickness, across, view.length});
    const int offset = std::max(0,across-width-view.ui->px(4));
    const double radius = width * .5;
    for (int y=0; y<h; ++y) std::fill_n(bitmap.pixels+y*surface.width,w,0x01000000u);
    for (int i=0; i<view.length; ++i) {
        const double dy = std::max(0.,radius-.5-std::min(i,view.length-1-i));
        for (int j=0; j<width; ++j) {
            const double dx = j+.5-radius;
            const DWORD a = dy ? static_cast<DWORD>(view.opacity * std::clamp(radius+.5-std::sqrt(dx*dx+dy*dy),0.,1.)) : view.opacity;
            const int x = view.vertical ? offset+j : view.start+i;
            const int y = view.vertical ? view.start+i : offset+j;
            bitmap.pixels[y*surface.width+x] = (a<<24) | ((GetRValue(view.color)*a/255)<<16) |
                ((GetGValue(view.color)*a/255)<<8) | (GetBValue(view.color)*a/255);
        }
    }
    const auto previous = SelectObject(surface.dc,bitmap.handle);
    if (!previous || previous == HGDI_ERROR) return false;
    BLENDFUNCTION blend{AC_SRC_OVER,0,255,AC_SRC_ALPHA};
    SIZE size{w,h};
    POINT source{};
    const bool ok = print ? AlphaBlend(print,origin.x,origin.y,w,h,surface.dc,0,0,w,h,blend) != FALSE :
        UpdateLayeredWindow(view.window,nullptr,nullptr,&size,surface.dc,&source,0,&blend,ULW_ALPHA) != FALSE;
    SelectObject(surface.dc,previous);
    return ok;
}

LRESULT CALLBACK scrollbar_proc(HWND window,UINT message,WPARAM wp,LPARAM lp);
HWND create_scrollbar_view(HWND parent, ScrollbarView& view) noexcept {
    static constexpr wchar_t name[] = L"FW3.UI.ScrollbarView";
    const auto module = GetModuleHandleW(nullptr);
    static const bool registered = [module] {
        WNDCLASSW cls{};
        cls.lpfnWndProc = scrollbar_proc;
        cls.hCursor = LoadCursorW(nullptr,IDC_ARROW);
        cls.hInstance = module;
        cls.lpszClassName = name;
        return RegisterClassW(&cls) != 0;
    }();
    return registered ? CreateWindowExW(WS_EX_LAYERED|WS_EX_NOACTIVATE|WS_EX_NOINHERITLAYOUT,name,L"",
        WS_CHILD|WS_CLIPSIBLINGS,0,0,0,0,parent,nullptr,module,&view) : nullptr;
}

void refresh_scrollbar(ScrollbarView& view, RECT bounds, bool repaint = false) noexcept {
    SCROLLINFO range{sizeof(range),SIF_RANGE|SIF_PAGE|SIF_POS};
    const int extent = view.vertical ? bounds.bottom-bounds.top : bounds.right-bounds.left;
    const int pad = view.ui->px(4);
    const int track = extent-2*pad;
    if (IsRectEmpty(&bounds) || track<2 || !GetScrollInfo(view.target,scroll_axis(view),&range) ||
        scroll_span(range)<=0) {
        if (!view.standalone && view.window && !IsRectEmpty(&view.bounds)) {
            view.bounds = {};
            view.hot = false;
            view.grab = -1;
            if (GetCapture()==view.window) ReleaseCapture();
            ShowWindow(view.window,SW_HIDE);
        }
        return;
    }
    if (!view.window) view.window = create_scrollbar_view(view.target,view);
    if (!view.window) return;
    const auto span = scroll_span(range);
    const auto total = static_cast<long long>(range.nMax)-range.nMin+1;
    const int length = std::min(track-1,std::max(view.ui->px(32),static_cast<int>(track*static_cast<long long>(range.nPage)/total)));
    view.travel = track-length;
    const auto position = std::clamp(static_cast<long long>(range.nPos)-range.nMin,0LL,span);
    const int start = pad+static_cast<int>((view.travel*position+span/2)/span);
    const BYTE alpha = view.grab>=0 ? 255 : view.hot ? 235 : 173;
    const int thickness = view.ui->px(view.grab>=0 || view.hot ? 7 : 4);
    const auto color = view.grab>=0 ? view.ui->colors().accent :
        view.ui->theme()==Theme::dark ? RGB(192,217,242) : RGB(33,65,107);
    // ScrollWindowEx(SW_SCROLLCHILDREN) can move the layer along with the rows.
    RECT actual{};
    if (!view.standalone && GetWindowRect(view.window,&actual))
        MapWindowPoints(nullptr,view.target,reinterpret_cast<POINT*>(&actual),2);
    const bool move = !EqualRect(&view.bounds,&bounds) || (!view.standalone && !EqualRect(&actual,&bounds));
    if (!move && !repaint && view.start==start && view.length==length && view.color==color &&
        view.opacity==alpha && view.thickness==thickness) return;
    view.bounds=bounds;
    view.start=start;
    view.length=length;
    view.color=color;
    view.opacity=alpha;
    view.thickness=thickness;
    if (move && !view.standalone)
        SetWindowPos(view.window,HWND_TOP,bounds.left,bounds.top,bounds.right-bounds.left,bounds.bottom-bounds.top,
                     SWP_NOACTIVATE|SWP_NOCOPYBITS|SWP_DEFERERASE);
    if (render_scrollbar(view) && !view.standalone && !(GetWindowLongPtrW(view.window,GWL_STYLE)&WS_VISIBLE))
        ShowWindow(view.window,SW_SHOWNA);
}

void update_scrollbars(HWND list,ListStyle& state,bool repaint=false) noexcept {
    if (state.updating) return;
    state.updating=true;
    RECT client{};
    const auto style = GetWindowLongPtrW(list,GWL_STYLE);
    if (!state.ui->high_contrast() && (style&WS_VISIBLE)) GetClientRect(list,&client);
    auto v=client, h=client;
    const int width=state.ui->px(16);
    v.left=std::max(v.left,v.right-width);
    h.top=std::max(h.top,h.bottom-width);
    if ((style&WS_HSCROLL) && h.top>0) v.bottom=h.top;
    if ((style&WS_VSCROLL) && v.left>0) h.right=v.left;
    if (state.report && (style&WS_VSCROLL)) {
        const auto header=ListView_GetHeader(list);
        RECT r{};
        if (header && (GetWindowLongPtrW(header,GWL_STYLE)&WS_VISIBLE) && GetWindowRect(header,&r)) {
            MapWindowPoints(nullptr,list,reinterpret_cast<POINT*>(&r),2);
            v.top=std::max(v.top,r.bottom);
        }
    }
    for (auto* view : {&state.vertical,&state.horizontal}) {
        view->ui=state.ui;
        view->target=list;
        const auto flag=view->vertical ? WS_VSCROLL : WS_HSCROLL;
        refresh_scrollbar(*view,style&flag ? (view->vertical?v:h) : RECT{},repaint);
    }
    state.updating=false;
}

void scroll_to_thumb(ScrollbarView& view,int coordinate) noexcept {
    SCROLLINFO range{sizeof(range),SIF_RANGE|SIF_PAGE|SIF_POS};
    const int axis=scroll_axis(view);
    const auto target=view.target;
    if (view.travel<=0 || !GetScrollInfo(target,axis,&range) || scroll_span(range)<=0) return;
    const auto delta=std::clamp(coordinate-view.grab-view.ui->px(4),0,view.travel);
    const int next=static_cast<int>(range.nMin+(delta*scroll_span(range)+view.travel/2)/view.travel);
    if (next==range.nPos) return;
    wchar_t name[32]{};
    GetClassNameW(target,name,32);
    if (!_wcsicmp(name,WC_LISTBOXW)) {
        RECT client{};
        GetClientRect(target,&client);
        const int rows = view.vertical ? 1 : std::max(1L,client.bottom /
            std::max(1L,static_cast<LONG>(SendMessageW(target,LB_GETITEMHEIGHT,0,0))));
        SendMessageW(target,LB_SETTOPINDEX,static_cast<WPARAM>(next)*rows,0);
        return;
    }
    // Common controls consult the native thumb's private tracking state, which
    // isn't populated by a client-area drag. Use their full-width scroll APIs.
    if (!_wcsicmp(name,WC_LISTVIEWW)) {
        int unit=1;
        RECT row{};
        if (view.vertical && (GetWindowLongPtrW(target,GWL_STYLE)&LVS_TYPEMASK)==LVS_REPORT &&
            !ListView_IsGroupViewEnabled(target) && ListView_GetItemRect(target,0,&row,LVIR_BOUNDS))
            unit=std::max(1L,row.bottom-row.top);
        const int pixels=static_cast<int>(std::clamp((static_cast<long long>(next)-range.nPos)*unit,
                                                    -2147483647LL,2147483647LL));
        ListView_Scroll(target,view.vertical?0:pixels,view.vertical?pixels:0);
        return;
    }
    if (view.vertical && !_wcsicmp(name,WC_TREEVIEWW)) {
        auto node=TreeView_GetFirstVisible(target);
        const auto direction=next>range.nPos?TVGN_NEXTVISIBLE:TVGN_PREVIOUSVISIBLE;
        for (int count=std::abs(next-range.nPos);node && count--;)
            node=TreeView_GetNextItem(target,node,direction);
        if (node) TreeView_SelectSetFirstVisible(target,node);
        return;
    }
    if (!_wcsnicmp(name,L"RichEdit",8)) {
        POINT pos{};
        SendMessageW(target,EM_GETSCROLLPOS,0,reinterpret_cast<LPARAM>(&pos));
        (view.vertical?pos.y:pos.x)=next;
        SendMessageW(target,EM_SETSCROLLPOS,0,reinterpret_cast<LPARAM>(&pos));
        return;
    }
    if (view.vertical && !_wcsicmp(name,WC_EDITW)) {
        SendMessageW(target,EM_LINESCROLL,0,next-range.nPos);
        return;
    }
    const auto saved=scrollCommand;
    scrollCommand={target,axis,next};
    SendMessageW(view.standalone?GetParent(target):target,view.vertical?WM_VSCROLL:WM_HSCROLL,
                 MAKEWPARAM(SB_THUMBTRACK,next),view.standalone?reinterpret_cast<LPARAM>(target):0);
    scrollCommand=saved;
}

bool scrollbar_input(HWND hwnd, ScrollbarView& view, UINT msg, WPARAM wp, LPARAM lp) noexcept {
    const int point=view.vertical?GET_Y_LPARAM(lp):GET_X_LPARAM(lp);
    switch(msg) {
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
        SendMessageW(view.standalone?GetParent(hwnd):view.target,msg,wp,lp);
        return true;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK:
        if (point<view.start || point>=view.start+view.length) {
            SendMessageW(view.standalone?GetParent(hwnd):view.target,view.vertical?WM_VSCROLL:WM_HSCROLL,
                point<view.start?SB_PAGEUP:SB_PAGEDOWN,view.standalone?reinterpret_cast<LPARAM>(hwnd):0);
            return true;
        }
        SetCapture(hwnd);
        view.grab=point-view.start;
        break;
    case WM_MOUSEMOVE:
        if (view.grab>=0) { scroll_to_thumb(view,point); return true; }
        if (view.hot) return true;
        { TRACKMOUSEEVENT leave{sizeof(leave),TME_LEAVE,hwnd,0};
          view.hot=TrackMouseEvent(&leave)!=FALSE; }
        break;
    case WM_MOUSELEAVE:
        view.hot=false;
        break;
    case WM_LBUTTONUP: case WM_CANCELMODE:
        if (GetCapture()==hwnd) ReleaseCapture();
        return true;
    case WM_CAPTURECHANGED:
        view.grab=-1;
        break;
    default: return false;
    }
    refresh_scrollbar(view,view.bounds);
    return true;
}

LRESULT CALLBACK scrollbar_proc(HWND hwnd,UINT msg,WPARAM wp,LPARAM lp) {
    auto* view=reinterpret_cast<ScrollbarView*>(GetWindowLongPtrW(hwnd,GWLP_USERDATA));
    if (msg==WM_NCCREATE) {
        view=static_cast<ScrollbarView*>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams);
        SetWindowLongPtrW(hwnd,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(view));
    } else if (msg==WM_NCDESTROY) {
        if (view) view->window=nullptr;
    } else if (view && scrollbar_input(hwnd,*view,msg,wp,lp)) return 0;
    return DefWindowProcW(hwnd,msg,wp,lp);
}

LRESULT CALLBACK list_proc(HWND,UINT,WPARAM,LPARAM,UINT_PTR,DWORD_PTR) noexcept;
thread_local HWINEVENTHOOK scrollbarEvents{};
thread_local unsigned styledScrollbarCount{};

void CALLBACK scrollbar_value_changed(HWINEVENTHOOK,DWORD,HWND control,LONG object,LONG child,DWORD,DWORD) noexcept {
    if (child != CHILDID_SELF || (object != OBJID_VSCROLL && object != OBJID_HSCROLL)) return;
    DWORD_PTR data{};
    if (GetWindowSubclass(control,list_proc,subclassId,&data))
        update_scrollbars(control,*reinterpret_cast<ListStyle*>(data));
}

RECT report_group_viewport(HWND list) noexcept {
    RECT area{};
    GetClientRect(list, &area);
    if (const auto header = ListView_GetHeader(list); header && IsWindowVisible(header)) {
        RECT bounds{};
        if (GetWindowRect(header, &bounds)) {
            MapWindowPoints(nullptr, list, reinterpret_cast<POINT*>(&bounds), 2);
            area.top = std::max(area.top, bounds.bottom);
        }
    }
    return area;
}

bool report_group_header(HWND list, int id, RECT viewport, RECT& area) noexcept {
    if (!ListView_GetGroupRect(list, id, LVGGR_HEADER, &area) || area.top >= area.bottom) return false;
    area.left = viewport.left;
    area.right = viewport.right;
    return area.bottom > viewport.top && area.top < viewport.bottom;
}

int report_group_at(HWND list, POINT pointer) noexcept {
    if (!ListView_IsGroupViewEnabled(list)) return -1;
    const auto viewport = report_group_viewport(list);
    if (!PtInRect(&viewport, pointer)) return -1;
    const int count = static_cast<int>(ListView_GetGroupCount(list));
    for (int index = 0; index < count; ++index) {
        LVGROUP group{};
        group.cbSize = sizeof group;
        group.mask = LVGF_GROUPID | LVGF_STATE;
        group.stateMask = LVGS_COLLAPSIBLE;
        RECT area{};
        if (ListView_GetGroupInfoByIndex(list, index, &group) && (group.state & LVGS_COLLAPSIBLE) &&
            report_group_header(list, group.iGroupId, viewport, area) && PtInRect(&area, pointer))
            return group.iGroupId;
    }
    return -1;
}

void toggle_report_group(HWND list, int id) noexcept {
    const bool collapsed = (ListView_GetGroupState(list, id, LVGS_COLLAPSED) & LVGS_COLLAPSED) != 0;
    if (!collapsed) {
        int row = -1;
        while ((row = ListView_GetNextItem(list, row, LVNI_SELECTED)) >= 0) {
            LVITEMW item{};
            item.mask = LVIF_GROUPID;
            item.iItem = row;
            if (ListView_GetItem(list, &item) && item.iGroupId == id)
                ListView_SetItemState(list, row, 0, LVIS_SELECTED | LVIS_FOCUSED);
        }
    }
    ListView_SetGroupState(list, id, LVGS_COLLAPSED | LVGS_FOCUSED,
                           LVGS_FOCUSED | (collapsed ? 0 : LVGS_COLLAPSED));
}

bool set_group_header_image(HWND list, ListStyle& state, int height) noexcept {
    const auto images = ImageList_Create(1, height, ILC_COLOR32 | ILC_MASK, 1, 0);
    if (!images) return false;
    BITMAPINFO format{};
    format.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    format.bmiHeader.biWidth = 1;
    format.bmiHeader.biHeight = height;
    format.bmiHeader.biPlanes = 1;
    format.bmiHeader.biBitCount = 32;
    void* pixels = nullptr;
    const auto bitmap = CreateDIBSection(nullptr, &format, DIB_RGB_COLORS, &pixels, nullptr, 0);
    int index = -1;
    if (bitmap && pixels) {
        std::memset(pixels, 0, static_cast<size_t>(height) * sizeof(DWORD));
        index = ImageList_AddMasked(images, bitmap, RGB(0, 0, 0));
    }
    if (bitmap) DeleteObject(bitmap);
    if (index == -1) {
        ImageList_Destroy(images);
        return false;
    }
    ListView_SetGroupHeaderImageList(list, images);
    if (state.groupHeaderImages) ImageList_Destroy(state.groupHeaderImages);
    state.groupHeaderImages = images;
    return true;
}

void resize_group_headers(HWND list, ListStyle& state) noexcept {
    if (!state.sizeGroupHeaders || !ListView_IsGroupViewEnabled(list)) return;
    LVGROUP first{};
    first.cbSize = sizeof(first);
    first.mask = LVGF_GROUPID;
    if (!ListView_GetGroupInfoByIndex(list, 0, &first)) return;

    int imageWidth = 0, imageHeight = 0;
    const auto rowImages = ListView_GetImageList(list, LVSIL_SMALL);
    RECT row{};
    ListView_GetItemRect(list, 0, &row, LVIR_BOUNDS);
    int rowHeight = static_cast<int>(row.bottom - row.top);
    if (rowImages && ImageList_GetIconSize(rowImages, &imageWidth, &imageHeight))
        rowHeight = std::max(rowHeight, imageHeight + 1);
    if (rowHeight <= 0) rowHeight = state.ui->px(metrics::detailsRow);
    const int target = MulDiv(rowHeight, 110, 100);
    RECT header{};
    if (!ListView_GetGroupRect(list, first.iGroupId, LVGGR_HEADER, &header)) return;
    const auto measured = header.bottom - header.top;
    if (measured == target || (!state.groupHeaderImages && measured >= target)) return;

    // A transparent title image reserves space in the native group layout.
    // Measure the resulting header because Windows adds theme-dependent padding.
    if (!set_group_header_image(list, state, target)) return;
    if (ListView_GetGroupRect(list, first.iGroupId, LVGGR_HEADER, &header)) {
        const int correction = target - static_cast<int>(header.bottom - header.top);
        if (correction) set_group_header_image(list, state, std::max(1, target + correction));
    }
}

LRESULT CALLBACK list_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
                            UINT_PTR id, DWORD_PTR ref) noexcept {
    auto& state = *reinterpret_cast<ListStyle*>(ref);
    const auto& ui = *state.ui;
    if (message==WM_NCCALCSIZE && !ui.high_contrast()) {
        auto& area=wParam ? reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam)->rgrc[0] : *reinterpret_cast<RECT*>(lParam);
        const RECT outer=area;
        const auto style=GetWindowLongPtrW(hwnd,GWL_STYLE);
        const auto result=DefSubclassProc(hwnd,message,wParam,lParam);
        // Keep the native frame, giving just its scrollbar gutters back to the client.
        if (style & WS_VSCROLL) {
            const int width=GetSystemMetricsForDpi(SM_CXVSCROLL,ui.dpi());
            if (GetWindowLongPtrW(hwnd,GWL_EXSTYLE)&WS_EX_LEFTSCROLLBAR)
                area.left=std::max(outer.left,area.left-width);
            else area.right=std::min(outer.right,area.right+width);
        }
        if (style & WS_HSCROLL) area.bottom=std::min(outer.bottom,area.bottom+GetSystemMetricsForDpi(SM_CYHSCROLL,ui.dpi()));
        return result;
    }
    if (state.report && !ui.high_contrast()) {
        if (message == WM_LBUTTONDOWN) {
            const int group = report_group_at(hwnd, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
            if (group != -1) {
                SetFocus(hwnd);
                state.pressedGroup = group;
                SetCapture(hwnd);
                return 0;
            }
        } else if (message == WM_LBUTTONUP && state.pressedGroup != -1) {
            const int group = state.pressedGroup;
            state.pressedGroup = -1;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (group == report_group_at(hwnd, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}))
                toggle_report_group(hwnd, group);
            return 0;
        } else if (message == WM_CAPTURECHANGED) {
            state.pressedGroup = -1;
        }
    }
    if (message == WM_DESTROY && state.groupHeaderImages) {
        ListView_SetGroupHeaderImageList(hwnd, nullptr);
        ImageList_Destroy(state.groupHeaderImages);
        state.groupHeaderImages = nullptr;
    }
    if (message == WM_NOTIFY && state.report && !ui.high_contrast()) {
        const auto* header = reinterpret_cast<const NMHDR*>(lParam);
        if (header->code == NM_CUSTOMDRAW && header->hwndFrom == ListView_GetHeader(hwnd))
            return draw_header(ui, *reinterpret_cast<NMCUSTOMDRAW*>(lParam));
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, list_proc, id);
        if (!--styledScrollbarCount && scrollbarEvents) {
            UnhookWinEvent(scrollbarEvents);
            scrollbarEvents = nullptr;
        }
        if (state.vertical.window) DestroyWindow(state.vertical.window);
        if (state.horizontal.window) DestroyWindow(state.horizontal.window);
        delete &state;
        return DefSubclassProc(hwnd, message, wParam, lParam);
    }
    if (message == WM_TIMER && !state.richEdit)
        return DefSubclassProc(hwnd, message, wParam, lParam);
    const auto result = DefSubclassProc(hwnd, message, wParam, lParam);
    switch (message) {
    case WM_PAINT: case WM_WINDOWPOSCHANGED: case WM_SHOWWINDOW: case WM_TIMER:
    case WM_KEYDOWN: case WM_CHAR: case WM_SETTEXT:
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL: case WM_NCMOUSEMOVE: case WM_NCMOUSELEAVE:
    case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK: case WM_CAPTURECHANGED: case WM_CANCELMODE:
    case LVM_ENABLEGROUPVIEW: case LVM_SETIMAGELIST:
    case LVM_SETITEMCOUNT: case LVM_DELETEALLITEMS: case LVM_SETGROUPINFO: case LVM_SCROLL: case LVM_ENSUREVISIBLE:
    case TVM_DELETEITEM: case TVM_EXPAND: case TVM_SELECTITEM: case TVM_ENSUREVISIBLE:
    case WM_SETREDRAW: case WM_SIZE: case LB_SETITEMHEIGHT:
    case LB_SETTOPINDEX: case LB_SETCURSEL: case LB_SETCOLUMNWIDTH: case LB_RESETCONTENT:
    case EM_SETSCROLLPOS: case EM_SCROLL: case EM_LINESCROLL: case EM_SCROLLCARET: case EM_STREAMIN:
    case WM_VSCROLL: case WM_HSCROLL: case WM_PRINT:
        break;
    default:
        return result;
    }
    DWORD_PTR current{};
    if (!GetWindowSubclass(hwnd, list_proc, id, &current) || current != ref) return result;
    if ((message == LVM_ENABLEGROUPVIEW && wParam && result != -1) ||
        (message == LVM_SETIMAGELIST && wParam == LVSIL_SMALL))
        resize_group_headers(hwnd, state);
    update_scrollbars(hwnd, state);
    if (message==WM_PRINT && (lParam&PRF_CLIENT) && !(lParam&PRF_CHILDREN)) {
        for (const auto* view:{&state.vertical,&state.horizontal})
            if (!IsRectEmpty(&view->bounds))
                render_scrollbar(*view,reinterpret_cast<HDC>(wParam),{view->bounds.left,view->bounds.top});
    }
    return result;
}

bool attach_scrollbars(const Context& ui, HWND control, bool report) noexcept {
    DWORD_PTR data = 0;
    if (GetWindowSubclass(control, list_proc, subclassId, &data)) {
        auto& state = *reinterpret_cast<ListStyle*>(data);
        state.ui = &ui;
        state.report = state.report || report;
        if (state.contrast!=ui.high_contrast()) {
            state.contrast=ui.high_contrast();
            SetWindowPos(control,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
        }
        update_scrollbars(control, state, true);
    } else {
        auto* state = new (std::nothrow) ListStyle{&ui, report};
        if (!state) return false;
        if (!SetWindowSubclass(control, list_proc, subclassId, reinterpret_cast<DWORD_PTR>(state))) {
            delete state;
            return false;
        }
        wchar_t className[32]{};
        GetClassNameW(control,className,static_cast<int>(std::size(className)));
        state->richEdit = _wcsicmp(className,MSFTEDIT_CLASS) == 0 || _wcsnicmp(className,L"RichEdit",8) == 0;
        if (!styledScrollbarCount++)
            scrollbarEvents = SetWinEventHook(EVENT_OBJECT_VALUECHANGE,EVENT_OBJECT_VALUECHANGE,nullptr,
                scrollbar_value_changed,GetCurrentProcessId(),GetCurrentThreadId(),WINEVENT_OUTOFCONTEXT);
        state->contrast=ui.high_contrast();
        SetWindowPos(control,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE|SWP_FRAMECHANGED);
        update_scrollbars(control, *state);
    }
    RedrawWindow(control, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
    return true;
}

LRESULT CALLBACK report_selection_proc(HWND parent, UINT message, WPARAM wp, LPARAM lp,
                                       UINT_PTR id, DWORD_PTR) noexcept {
    if (message == WM_NCDESTROY) RemoveWindowSubclass(parent, report_selection_proc, id);
    const auto result = DefSubclassProc(parent, message, wp, lp);
    if (message != WM_NOTIFY || !lp || (result & CDRF_SKIPDEFAULT)) return result;

    const auto& header = *reinterpret_cast<const NMHDR*>(lp);
    DWORD_PTR ref{};
    if (header.code != NM_CUSTOMDRAW ||
        !GetWindowSubclass(header.hwndFrom, list_proc, subclassId, &ref)) return result;
    const auto& style = *reinterpret_cast<const ListStyle*>(ref);
    const auto& ui = *style.ui;
    const bool darkTheme = ui.theme() == Theme::dark;
    if (!style.report || ui.high_contrast() || (!darkTheme && style.alertColumn < 0)) return result;

    auto& draw = *reinterpret_cast<NMLVCUSTOMDRAW*>(lp);
    const auto stage = draw.nmcd.dwDrawStage;
    if (stage == CDDS_PREPAINT) return result | CDRF_NOTIFYITEMDRAW;
    if (draw.dwItemType != LVCDI_ITEM ||
        (stage != CDDS_ITEMPREPAINT && stage != (CDDS_ITEMPREPAINT | CDDS_SUBITEM))) return result;
    const bool alert = stage == (CDDS_ITEMPREPAINT | CDDS_SUBITEM) && draw.iSubItem == style.alertColumn;
    const auto requested = stage == CDDS_ITEMPREPAINT && style.alertColumn >= 0 ?
        result | CDRF_NOTIFYSUBITEMDRAW : result;
    if (style.alertColumn >= 0) draw.clrText = alert ? ui.colors().error : ui.colors().text;

    const auto list = header.hwndFrom;
    const auto row = static_cast<int>(draw.nmcd.dwItemSpec);
    if (!(ListView_GetItemState(list, row, LVIS_SELECTED) & LVIS_SELECTED)) return requested;
    const bool focused = GetFocus() == list;
    if (!focused && !(GetWindowLongPtrW(list, GWL_STYLE) & LVS_SHOWSELALWAYS)) return requested;

    // Native selection colors override clrTextBk unless the draw state is cleared.
    // The list keeps its real selection and continues to draw text, icons and focus.
    draw.nmcd.uItemState &= ~CDIS_SELECTED;
    draw.clrTextBk = focused ? ui.colors().pressed : ui.colors().hover;
    draw.clrText = alert ? ui.colors().error : ui.colors().text;
    return stage == CDDS_ITEMPREPAINT ? result | CDRF_NOTIFYSUBITEMDRAW : result;
}

LRESULT CALLBACK header_proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam,
                              UINT_PTR id, DWORD_PTR ref) noexcept {
    if (message == HDM_LAYOUT) {
        const auto result = DefSubclassProc(hwnd, message, wParam, lParam);
        if (result && (GetWindowLongPtrW(hwnd, GWL_STYLE) & HDS_HIDDEN) == 0) {
            const auto& ui = *reinterpret_cast<const Context*>(ref);
            const auto& layout = *reinterpret_cast<const HDLAYOUT*>(lParam);
            const int height = ui.px(details_header_height(ui));
            layout.prc->top += height - layout.pwpos->cy;
            layout.pwpos->cy = height;
        }
        return result;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, header_proc, id);
    return DefSubclassProc(hwnd, message, wParam, lParam);
}

} // namespace

bool enable_per_monitor_dpi() noexcept {
    return SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2) ||
           AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
}

Context::~Context() {
    release_previous_fonts();
    for (const auto font : fonts_) if (font) DeleteObject(font);
    if (surface_) DeleteObject(surface_);
}

void Context::release_previous_fonts() noexcept {
    for (auto& font : previousFonts_) {
        if (font) DeleteObject(font);
        font = nullptr;
    }
}

bool Context::update_resources(UINT dpi, Theme theme, int bodyTextSize) noexcept {
    if (!dpi) dpi = baseDpi;
    HIGHCONTRASTW contrast{};
    contrast.cbSize = sizeof(contrast);
    const bool highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
                              (contrast.dwFlags & HCF_HIGHCONTRASTON);
    const auto palette = highContrast ? contrast_palette() : theme == Theme::dark ? dark : light;
    HBRUSH surface = surface_;
    if (!surface || palette.surface != colors_.surface) {
        surface = CreateSolidBrush(palette.surface);
        if (!surface) return false;
    }

    if (!fonts_[0] || dpi != dpi_ || bodyTextSize != bodyTextSize_) {
        struct Spec { int size, weight; };
        const Spec specs[]{{metrics::captionText, FW_NORMAL}, {bodyTextSize, FW_NORMAL},
                           {bodyTextSize, FW_SEMIBOLD}, {metrics::titleText, FW_SEMIBOLD},
                           {metrics::captionText - 1, FW_NORMAL}, {metrics::captionText - 2, FW_NORMAL}};
        HFONT next[std::size(specs)]{};
        for (size_t i = 0; i < std::size(next); ++i) {
            LOGFONTW description{};
            description.lfHeight = -scale(specs[i].size, dpi);
            description.lfWeight = specs[i].weight;
            description.lfCharSet = DEFAULT_CHARSET;
            description.lfQuality = CLEARTYPE_QUALITY;
            lstrcpyW(description.lfFaceName, L"Segoe UI");
            next[i] = CreateFontIndirectW(&description);
            if (!next[i]) {
                for (const auto font : next) if (font) DeleteObject(font);
                if (surface != surface_) DeleteObject(surface);
                return false;
            }
        }
        // Existing HWNDs still reference these fonts until the host reapplies them.
        release_previous_fonts();
        for (size_t i = 0; i < std::size(next); ++i) {
            previousFonts_[i] = fonts_[i];
            fonts_[i] = next[i];
        }
    }

    if (surface_ && surface_ != surface) DeleteObject(surface_);
    surface_ = surface;
    dpi_ = dpi;
    bodyTextSize_ = bodyTextSize;
    theme_ = theme;
    highContrast_ = highContrast;
    colors_ = palette;
    return true;
}

bool Context::update_media_resources(UINT dpi, Theme theme) noexcept {
    if (!update_resources(dpi, theme, 13)) return false;
    if (highContrast_) return true;
    if (theme == Theme::dark) {
        colors_.subtle = hex(0x101A20);
        colors_.surface = hex(0x0B151C);
        colors_.line = hex(0x30414A);
        colors_.muted = hex(0x9EB1BA);
        colors_.accent = hex(0x70E1C4);
        colors_.hover = hex(0x22343B);
        colors_.pressed = hex(0x27484B);
        colors_.focus = hex(0x92EDD5);
        const auto brush = CreateSolidBrush(colors_.surface);
        if (!brush) return false;
        DeleteObject(surface_);
        surface_ = brush;
    } else {
        colors_.accent = hex(0x007867);
        colors_.focus = hex(0x007867);
    }
    return true;
}

void Context::apply_window_theme(HWND window) const noexcept {
    const BOOL darkTitle = !highContrast_ && theme_ == Theme::dark;
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &darkTitle, sizeof(darkTitle));
    const COLORREF caption = darkTitle ? colors_.surface : DWMWA_COLOR_DEFAULT;
    const COLORREF title = darkTitle ? colors_.text : DWMWA_COLOR_DEFAULT;
    DwmSetWindowAttribute(window, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
    DwmSetWindowAttribute(window, DWMWA_TEXT_COLOR, &title, sizeof(title));
    // Labels can keep identical text, bounds and fonts across a palette change.
    // Queue the entire tree together; hosts may still be updating child styles.
    RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

RECT Context::rect(int left, int top, int right, int bottom) const noexcept {
    return {px(left), px(top), px(right), px(bottom)};
}

HFONT Context::font(Type type) const noexcept {
    return fonts_[static_cast<unsigned>(type)];
}

void Context::set_font(HWND control, Type type) const noexcept {
    const auto next = reinterpret_cast<WPARAM>(font(type));
    if (control && static_cast<WPARAM>(SendMessageW(control,WM_GETFONT,0,0)) != next)
        SendMessageW(control,WM_SETFONT,next,FALSE);
}

void paint_thumbnail_tile(HDC dc, HDC bitmapDc, RECT square, RECT label, const Context& ui,
                          HBITMAP bitmap, SIZE size, bool alpha, const wchar_t* name, bool selected) noexcept {
    const auto& palette = ui.colors();
    fill(dc, square, palette.surface);
    const int inset = ui.px(space::xs);
    const auto edge = square.right - square.left - 2 * inset;
    if (bitmap && bitmapDc && edge > 0 && size.cx > 0 && size.cy > 0) {
        const auto largest = std::max(size.cx, size.cy);
        const auto width = std::max(1, MulDiv(size.cx, edge, largest));
        const auto height = std::max(1, MulDiv(size.cy, edge, largest));
        const auto x = square.left + inset + (edge - width) / 2;
        const auto y = square.top + inset + (edge - height) / 2;
        const auto previous = SelectObject(bitmapDc, bitmap);
        if (previous && previous != HGDI_ERROR) {
            if (alpha) {
                const BLENDFUNCTION blend{AC_SRC_OVER, 0, 255, AC_SRC_ALPHA};
                AlphaBlend(dc, x, y, width, height, bitmapDc, 0, 0, size.cx, size.cy, blend);
            } else if (width == size.cx && height == size.cy) {
                BitBlt(dc, x, y, width, height, bitmapDc, 0, 0, SRCCOPY);
            } else {
                const auto mode = SetStretchBltMode(dc, COLORONCOLOR);
                StretchBlt(dc, x, y, width, height, bitmapDc, 0, 0, size.cx, size.cy, SRCCOPY);
                SetStretchBltMode(dc, mode);
            }
            SelectObject(bitmapDc, previous);
        }
    }
    frame(dc, square, selected ? palette.focus : palette.line, ui.px(selected ? 2 : 1));
    if (selected) fill(dc, label, palette.hover);
    label.left += inset;
    label.right -= inset;
    ui.text(dc, label, name, Type::body, palette.text,
            DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
}

void Context::text(HDC dc, RECT area, const wchar_t* value, Type type, COLORREF color, UINT format) const noexcept {
    const auto oldFont = SelectObject(dc, font(type));
    const auto oldColor = SetTextColor(dc, color);
    const auto oldMode = SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, value, -1, &area, format);
    SetBkMode(dc, oldMode);
    SetTextColor(dc, oldColor);
    SelectObject(dc, oldFont);
}

COLORREF Context::status_color(Status status) const noexcept {
    if (status == Status::positive) return colors_.positive;
    if (status == Status::error) return colors_.error;
    return colors_.muted;
}

void fill(HDC dc, RECT area, COLORREF color) noexcept {
    const auto previous = SetDCBrushColor(dc, color);
    FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetDCBrushColor(dc, previous);
}

COLORREF detail::rounded_face(HDC dc, RECT area, const Context& ui, COLORREF face, COLORREF edge,
                              int radius, int stroke) noexcept {
    // A 1 DIP outline rounds to two whole pixels at 150%. Keep its visual
    // weight continuous without placing the straight edges between pixels.
    if (!ui.high_contrast() && face != edge && stroke == ui.px(1) && stroke > 1)
        edge = soft_outline(ui,face,edge,std::min(100,MulDiv(100,ui.dpi(),baseDpi*stroke)));
    if (!radius && face == edge) fill(dc,area,face);
    else paint_rounded_frame(dc,area,face,edge,ui.high_contrast() ? 0 : radius,stroke);
    return edge;
}

void frame(HDC dc, RECT r, COLORREF color, int n) noexcept {
    if (r.right - r.left < 2 * n || r.bottom - r.top < 2 * n) return;
    fill(dc, {r.left, r.top, r.right, r.top + n}, color);
    fill(dc, {r.left, r.bottom - n, r.right, r.bottom}, color);
    fill(dc, {r.left, r.top + n, r.left + n, r.bottom - n}, color);
    fill(dc, {r.right - n, r.top + n, r.right, r.bottom - n}, color);
}

static bool at_bounds(HWND control, HWND parent, const RECT& area) noexcept {
    RECT current{};
    if (!GetWindowRect(control, &current)) return false;
    MapWindowPoints(HWND_DESKTOP, parent, reinterpret_cast<POINT*>(&current), 2);
    return EqualRect(&current, &area) != FALSE;
}

void place(HWND control, RECT area) noexcept {
    if (!control || ((GetWindowLongPtrW(control, GWL_STYLE) & WS_CHILD) &&
                     at_bounds(control, GetParent(control), area))) return;
    const UINT batch = paneLayoutOwner && GetParent(control) == paneLayoutOwner
        ? SWP_NOREDRAW | SWP_NOCOPYBITS | SWP_DEFERERASE : 0;
    SetWindowPos(control, nullptr, area.left, area.top, std::max(0L, area.right - area.left),
                 std::max(0L, area.bottom - area.top), SWP_NOZORDER | SWP_NOACTIVATE | batch);
}

void place_windows(std::span<const WindowPlacement> items) noexcept {
    constexpr UINT placementFlags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | SWP_DEFERERASE;
    // SWP_DEFERERASE works with SetWindowPos. DeferWindowPos rejects it and can leave the batch's USER object allocated.
    for (const auto& item : items) {
        if (!item.window) continue;
        const auto& area = item.bounds;
        const auto style = GetWindowLongPtrW(item.window, GWL_STYLE);
        UINT visibility{};
        if (item.visibility > 0 && !(style & WS_VISIBLE)) visibility = SWP_SHOWWINDOW;
        if (item.visibility < 0 && (style & WS_VISIBLE)) visibility = SWP_HIDEWINDOW;
        const auto parent = GetParent(item.window);
        if (!visibility && at_bounds(item.window, parent, area)) continue;
        const bool resizingPane = parent && parent == paneLayoutOwner;
        const auto flags = placementFlags | (resizingPane ? SWP_NOREDRAW : 0);
        SetWindowPos(item.window, nullptr, area.left, area.top, std::max(0L, area.right - area.left),
                     std::max(0L, area.bottom - area.top), flags | visibility);
    }
}

void apply_dpi_rect(HWND window, const RECT& r) noexcept {
    SetWindowPos(window, nullptr, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

SIZE window_size(HWND window, UINT dpi, int clientWidth, int clientHeight) noexcept {
    RECT size{0, 0, scale(clientWidth, dpi), scale(clientHeight, dpi)};
    AdjustWindowRectExForDpi(&size, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_STYLE)),
                            GetMenu(window) != nullptr, static_cast<DWORD>(GetWindowLongPtrW(window, GWL_EXSTYLE)), dpi);
    return {size.right - size.left, size.bottom - size.top};
}

bool style_button(HWND control, Button role) noexcept {
    return SetWindowSubclass(control, button_proc, subclassId, role == Button::primary ? primaryFlag : 0) != FALSE;
}

bool style_button(HWND control, Button role, ToolIcon icon, ButtonIconPlacement placement) noexcept {
    const auto flags = buttonToolIconFlag | (static_cast<DWORD_PTR>(icon) << buttonIconShift) |
                       (placement == ButtonIconPlacement::leading ? buttonIconLeadingFlag : 0) |
                       (role == Button::primary ? primaryFlag : 0);
    const bool styled = SetWindowSubclass(control, button_proc, subclassId, flags) != FALSE;
    if (styled) InvalidateRect(control, nullptr, FALSE);
    return styled;
}

static void paint_action_button(const Context& ui, const DRAWITEMSTRUCT& item, DWORD_PTR flags,
                                unsigned opacity) noexcept {
    const auto& c = ui.colors();
    const bool primary = (flags & primaryFlag) != 0;
    const bool hover = (flags & hoverFlag) != 0;
    const bool down = (item.itemState & ODS_SELECTED) != 0;
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    const bool focus = (item.itemState & ODS_FOCUS) != 0;
    auto background = c.surface;
    auto foreground = c.text;
    auto outline = c.border;
    if (disabled) {
        background = c.subtle;
        foreground = c.disabledText;
        outline = c.line;
    } else if (primary) {
        background = down ? c.accentPressed : hover ? c.accentHover : c.accent;
        foreground = c.onAccent;
        outline = background;
    } else if (down || hover) {
        background = down ? c.pressed : c.hover;
    }
    const auto tint = [&](COLORREF color) {
        return opacity == 100 ? color : soft_outline(ui,c.canvas,color,opacity);
    };
    fill(item.hDC,item.rcItem,tint(c.surface));
    paint_control_face(item.hDC,item.rcItem,ui,tint(background),tint(soft_outline(ui,background,outline,56)));
    foreground = tint(foreground);
    if (focus && !disabled) {
        auto inner = item.rcItem;
        InflateRect(&inner, -ui.px(3), -ui.px(3));
        frame(item.hDC, inner, primary ? foreground : c.focus, ui.px(1));
    }
    wchar_t caption[256]{};
    GetWindowTextW(item.hwndItem, caption, static_cast<int>(std::size(caption)));
    auto label = item.rcItem;
    InflateRect(&label, -ui.px(space::sm), 0);
    const UINT mnemonic = (SendMessageW(item.hwndItem, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL) ? DT_HIDEPREFIX : 0;
    if (flags & buttonToolIconFlag) {
        const int size = ui.px(metrics::commandIcon);
        const int gap = ui.px(space::xs);
        const auto oldFont = SelectObject(item.hDC, ui.font(Type::strong));
        SIZE measured{};
        GetTextExtentPoint32W(item.hDC, caption, static_cast<int>(wcslen(caption)), &measured);
        SelectObject(item.hDC, oldFont);
        const LONG x = (flags & buttonIconLeadingFlag) ? label.left :
            std::max(label.left, (label.left + label.right - measured.cx - size - gap) / 2);
        paint_tool_icon(item.hDC, ui, static_cast<ToolIcon>(
                           (flags & ~(buttonToolIconFlag | buttonIconLeadingFlag)) >> buttonIconShift),
                        {x, (label.top + label.bottom - size) / 2}, foreground);
        label.left = x + size + gap;
        ui.text(item.hDC, label, caption, Type::strong, foreground,
                mnemonic | DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
        return;
    }
    ui.text(item.hDC, label, caption, Type::strong, foreground,
            mnemonic | DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
}

bool draw_button(const Context& ui, const DRAWITEMSTRUCT& item) noexcept {
    DWORD_PTR flags{};
    if (item.CtlType != ODT_BUTTON || !GetWindowSubclass(item.hwndItem, button_proc, subclassId, &flags))
        return false;
    const auto start = reinterpret_cast<UINT_PTR>(GetPropW(item.hwndItem,revealProperty));
    unsigned opacity = 100;
    if (start && !ui.high_contrast() && !(item.itemState & (ODS_FOCUS | ODS_SELECTED))) {
        const auto elapsed = elapsed_ms(start);
        opacity = static_cast<unsigned>(100 * smooth_step(std::min(1.0,double(elapsed)/revealDuration)));
    }
    thread_local detail::PaintBuffer buffer;
    buffer.draw(item.hDC,item.rcItem,[&](HDC dc) {
        auto copy = item;
        copy.hDC = dc;
        paint_action_button(ui,copy,flags,opacity);
    });
    return true;
}

HBRUSH edit_colors(const Context& ui, HDC dc) noexcept {
    SetTextColor(dc, ui.colors().text);
    SetBkColor(dc, ui.colors().surface);
    return ui.surface_brush();
}

bool style_tool_button(HWND control,const Context& ui,ToolIcon icon,ToolLabel label,bool field) noexcept {
    const auto id = (static_cast<UINT_PTR>(icon) << toolLabelBits) | static_cast<UINT_PTR>(label);
    const auto parent = GetParent(control);
    const auto previous = reinterpret_cast<UINT_PTR>(GetPropW(control, toolButtonProperty));
    if (!parent || !SetWindowSubclass(parent, tool_button_parent_proc, 0, 0) ||
        !SetWindowSubclass(control, tool_button_proc, id, reinterpret_cast<DWORD_PTR>(&ui))) return false;
    if (!SetPropW(control, toolButtonProperty, reinterpret_cast<HANDLE>(id + 1))) {
        if (previous != id + 1) RemoveWindowSubclass(control, tool_button_proc, id);
        return false;
    }
    if (previous && previous != id + 1) {
        stop_bar(control);
        RemovePropW(control,barVisibleProperty);
        RemoveWindowSubclass(control, tool_button_proc, previous - 1);
    }
    if(field) SetPropW(control,toolFieldProperty,reinterpret_cast<HANDLE>(1));
    else RemovePropW(control,toolFieldProperty);
    if (hides_caption(label) && previous != id + 1)
        add_tooltip(control,LPSTR_TEXTCALLBACKW);
    InvalidateRect(control, nullptr, FALSE);
    return true;
}

bool style_device_tile_toggle(HWND control, const Context& ui) noexcept {
    if (!style_tool_button(control, ui, ToolIcon::none, ToolLabel::toggle)) return false;
    return SetPropW(control, deviceTileToggleProperty, reinterpret_cast<HANDLE>(1)) != FALSE;
}

namespace {
LRESULT CALLBACK tooltip_owner_proc(HWND owner, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) noexcept {
    if (message == WM_NOTIFY && lp) {
        const auto* header = reinterpret_cast<const NMHDR*>(lp);
        if (header->code == TTN_GETDISPINFOW && header->hwndFrom == GetPropW(owner,tooltipsProperty)) {
            auto& tip = *reinterpret_cast<NMTTDISPINFOW*>(lp);
            const auto control = reinterpret_cast<HWND>(header->idFrom);
            tip.szText[0] = 0;
            if (hides_caption(button_label(control))) {
                GetWindowTextW(control,tip.szText,static_cast<int>(std::size(tip.szText)));
                // TTS_NOPREFIX displays literal ampersands. Strip mnemonic prefixes.
                auto* out = tip.szText;
                for (auto* p = tip.szText; *p; ++p) {
                    if (*p == L'&' && p[1]) {
                        if (p[1] != L'&') continue;
                        ++p;
                    }
                    *out++ = *p;
                }
                *out = 0;
            }
            tip.lpszText = tip.szText;
            return 0;
        }
    }
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(owner, tooltip_owner_proc, id);
        if (const auto tooltip = reinterpret_cast<HWND>(RemovePropW(owner, tooltipsProperty)))
            DestroyWindow(tooltip);
    }
    return DefSubclassProc(owner, message, wp, lp);
}

LRESULT CALLBACK tooltip_control_proc(HWND control, UINT message, WPARAM wp, LPARAM lp,
                                      UINT_PTR id, DWORD_PTR ref) noexcept {
    if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(control, tooltip_control_proc, id);
        const auto owner = reinterpret_cast<HWND>(ref);
        if (const auto tooltip = reinterpret_cast<HWND>(GetPropW(owner, tooltipsProperty))) {
            TTTOOLINFOW info{sizeof(info)};
            info.hwnd = owner;
            info.uId = reinterpret_cast<UINT_PTR>(control);
            SendMessageW(tooltip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&info));
        }
    }
    return DefSubclassProc(control, message, wp, lp);
}
}

void add_tooltip(HWND control, const wchar_t* text) noexcept {
    const auto owner = GetParent(control);
    if (!owner) return;
    auto tooltip = reinterpret_cast<HWND>(GetPropW(owner, tooltipsProperty));
    if (!tooltip) {
        tooltip = CreateWindowExW(0, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP,
                                  CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT,
                                  owner, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (!tooltip) return;
        if (!SetWindowSubclass(owner, tooltip_owner_proc, 0, 0) || !SetPropW(owner, tooltipsProperty, tooltip)) {
            RemoveWindowSubclass(owner, tooltip_owner_proc, 0);
            DestroyWindow(tooltip);
            return;
        }
    }
    TTTOOLINFOW info{sizeof(info)};
    info.hwnd = owner;
    info.uId = reinterpret_cast<UINT_PTR>(control);
    info.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    info.lpszText = const_cast<wchar_t*>(text);
    DWORD_PTR ref{};
    if (GetWindowSubclass(control, tooltip_control_proc, 0, &ref)) {
        if (text == LPSTR_TEXTCALLBACKW) return; // Preserve an explicit description across restyles.
        SendMessageW(tooltip, TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&info));
    } else if (SendMessageW(tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&info)) &&
               !SetWindowSubclass(control, tooltip_control_proc, 0, reinterpret_cast<DWORD_PTR>(owner))) {
        SendMessageW(tooltip, TTM_DELTOOLW, 0, reinterpret_cast<LPARAM>(&info));
    }
}

void update_tooltip(HWND control, const wchar_t* text) noexcept {
    add_tooltip(control,text);
}

void draw_tool_icon(HDC dc,const Context& ui,ToolIcon icon,POINT origin,COLORREF color) noexcept {
    paint_tool_icon(dc,ui,icon,origin,color);
}

bool trace_tool_icon_path(HDC dc, ToolIcon icon, bool interior) noexcept {
    if (icon == ToolIcon::none || icon == ToolIcon::count ||
        (interior && icon != ToolIcon::palette && icon != ToolIcon::tonalSplit && icon != ToolIcon::opacity) ||
        !BeginPath(dc)) return false;
    constexpr UINT dpi = baseDpi * toolIconPathSize / metrics::commandIcon;
    if (paint_tool_shape(dc, dpi, icon, {}, RGB(0, 0, 0), 1, interior, !interior) &&
        EndPath(dc)) return true;
    AbortPath(dc);
    return false;
}

bool parse_decimal_tenths(std::wstring_view text,int& result) noexcept {
    if(text.empty()) return false;
    const bool negative=text.front()==L'-';
    if(negative||text.front()==L'+') text.remove_prefix(1);
    if(text.empty()) return false;
    long long whole=0;
    const long long limit=std::numeric_limits<int>::max()+static_cast<long long>(negative);
    while(!text.empty()&&text.front()>=L'0'&&text.front()<=L'9') {
        whole=whole*10+text.front()-L'0';
        if(whole>limit/10) return false;
        text.remove_prefix(1);
    }
    int fraction=0;
    if(!text.empty()) {
        if(text.size()!=2||(text.front()!=L'.'&&text.front()!=L',')||text[1]<L'0'||text[1]>L'9') return false;
        fraction=text[1]-L'0';
    }
    const auto scaled=whole*10+fraction;
    if(scaled>limit) return false;
    result=int(negative?-scaled:scaled);
    return true;
}

namespace {
struct DialogField {
    const Context* context;
    const wchar_t* unit;
    int minimum{}, maximum{}, wheelDelta{};
    const wchar_t* label{};
    bool tenths{};

    int label_width(HWND edit) const noexcept {
        if(!label) return 0;
        const auto dc=GetDC(edit);
        if(!dc) return 0;
        const auto& ui=*context;
        const auto old=SelectObject(dc,ui.font());
        SIZE size{};
        GetTextExtentPoint32W(dc,label,lstrlenW(label),&size);
        SelectObject(dc,old);
        ReleaseDC(edit,dc);
        return size.cx+ui.px(space::xs);
    }

    SIZE measure(HWND edit) const noexcept {
        const auto& ui=*context;
        SIZE result{0,ui.px(metrics::bodyText+4)};
        if(const auto dc=GetDC(edit)) {
            const auto font=SelectObject(dc,ui.font());
            TEXTMETRICW text{};
            if(GetTextMetricsW(dc,&text)) result.cy=text.tmHeight;
            SIZE suffix{};
            if(unit && GetTextExtentPoint32W(dc,unit,lstrlenW(unit),&suffix))
                result.cx=suffix.cx+ui.px(label?space::xs:8);
            SelectObject(dc,font);
            ReleaseDC(edit,dc);
        }
        return result;
    }
};

void refresh_dialog_field(HWND edit) noexcept {
    SetWindowPos(edit,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE|SWP_NOZORDER|SWP_FRAMECHANGED);
    RedrawWindow(edit,nullptr,nullptr,RDW_INVALIDATE|RDW_FRAME);
}

void paint_dialog_field_frame(HWND edit,HDC dc,const DialogField& field) noexcept {
    const int saved=SaveDC(dc);
    if(!saved) return;
    RECT window{}, client{};
    GetWindowRect(edit,&window);
    GetClientRect(edit,&client);
    POINT origin{};
    ClientToScreen(edit,&origin);
    OffsetRect(&client,origin.x-window.left,origin.y-window.top);
    const RECT full{0,0,window.right-window.left,window.bottom-window.top};
    ExcludeClipRect(dc,client.left,client.top,client.right,client.bottom);
    const auto& ui=*field.context;
    const auto& c=ui.colors();
    const bool enabled=IsWindowEnabled(edit)!=FALSE;
    const bool focused=enabled&&GetFocus()==edit;
    const auto hint=toolbar_field_text(ui,enabled,field.label&&focused,c.muted);
    if(field.label) {
        fill(dc,full,toolbar_field_background(ui,focused));
        ui.text(dc,{ui.px(6),client.top,client.left,client.bottom},field.label,Type::body,
            hint,DT_SINGLELINE|DT_VCENTER|DT_LEFT|DT_NOPREFIX);
    } else {
        fill(dc,full,c.surface);
        frame(dc,full,focused ? c.focus : enabled ? c.border : c.line,ui.px(1));
    }
    if(field.unit) {
        ui.text(dc,{client.right,field.label?client.top:0,full.right-ui.px(field.label?6:9),
            field.label?client.bottom:full.bottom},field.unit,Type::body,
                hint,DT_SINGLELINE|DT_VCENTER|DT_RIGHT|DT_NOPREFIX);
    }
    RestoreDC(dc,saved);
}

LRESULT CALLBACK dialog_field_proc(HWND edit,UINT message,WPARAM wp,LPARAM lp,
                                    UINT_PTR id,DWORD_PTR data) noexcept {
    auto* field=reinterpret_cast<DialogField*>(data);
    const auto& ui=*field->context;
    switch(message) {
    case WM_MOUSEWHEEL:
        if(field->minimum<field->maximum && IsWindowEnabled(edit) &&
           !(GetWindowLongPtrW(edit,GWL_STYLE)&ES_READONLY)) {
            field->wheelDelta+=GET_WHEEL_DELTA_WPARAM(wp);
            const int steps=field->wheelDelta/WHEEL_DELTA;
            field->wheelDelta%=WHEEL_DELTA;
            if(steps) {
                BOOL valid{};
                int value{};
                if(field->tenths) {
                    wchar_t text[32]{};
                    GetWindowTextW(edit,text,int(std::size(text)));
                    valid=parse_decimal_tenths(text,value);
                } else value=int(GetDlgItemInt(GetParent(edit),GetDlgCtrlID(edit),&valid,TRUE));
                const int step=field->tenths&&(GET_KEYSTATE_WPARAM(wp)&MK_SHIFT)?10:1;
                const auto next=std::clamp(static_cast<long long>(valid?value:field->minimum)+steps*step,
                    static_cast<long long>(field->minimum),static_cast<long long>(field->maximum));
                if(!valid||next!=value) {
                    if(field->tenths) {
                        wchar_t text[32]{};
                        swprintf_s(text,L"%ls%d.%d",next<0?L"-":L"",std::abs(int(next/10)),std::abs(int(next%10)));
                        SetWindowTextW(edit,text);
                    } else SetDlgItemInt(GetParent(edit),GetDlgCtrlID(edit),UINT(next),TRUE);
                }
            }
            return 0;
        }
        break;
    case WM_NCCALCSIZE: {
        auto& area=wp?reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0]:*reinterpret_cast<RECT*>(lp);
        const auto size=field->measure(edit);
        const auto pad=ui.px(field->label?6:9);
        const LONG width=std::max(0L,area.right-area.left);
        const LONG height=std::max(0L,area.bottom-area.top);
        const LONG line=std::min(height,size.cy+(field->label?0:ui.px(2)));
        area.top+=(height-line)/2;
        area.bottom=area.top+line;
        area.left+=field->label?std::min<LONG>(pad+field->label_width(edit),width):std::min<LONG>(pad,width/2);
        area.right=std::max(area.left,area.right-pad-size.cx);
        return 0;
    }
    case WM_NCHITTEST:
        return HTCLIENT;
    case WM_NCPAINT: {
        const auto dc=GetWindowDC(edit);
        if(!dc) return 0;
        paint_dialog_field_frame(edit,dc,*field);
        ReleaseDC(edit,dc);
        return 0;
    }
    case WM_PRINT:
        if (lp & PRF_NONCLIENT) {
            if ((lp & PRF_CHECKVISIBLE) && !IsWindowVisible(edit)) return 0;
            const auto dc=reinterpret_cast<HDC>(wp);
            paint_dialog_field_frame(edit,dc,*field);
            const int saved=SaveDC(dc);
            if (saved) {
                RECT window{}, client{};
                GetWindowRect(edit,&window);
                GetClientRect(edit,&client);
                POINT origin{};
                ClientToScreen(edit,&origin);
                OffsetViewportOrgEx(dc,origin.x-window.left,origin.y-window.top,nullptr);
                IntersectClipRect(dc,client.left,client.top,client.right,client.bottom);
                if (lp & PRF_ERASEBKGND) SendMessageW(edit,WM_ERASEBKGND,wp,0);
                if (lp & PRF_CLIENT) DefSubclassProc(edit,WM_PRINTCLIENT,wp,lp);
                RestoreDC(dc,saved);
            }
            return 0;
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(edit,dialog_field_proc,id);
        delete field;
        return DefSubclassProc(edit,message,wp,lp);
    }
    const auto result=DefSubclassProc(edit,message,wp,lp);
    if(message==WM_SETFONT || message==WM_DPICHANGED_AFTERPARENT) refresh_dialog_field(edit);
    if(message==WM_SETFOCUS || message==WM_KILLFOCUS || message==WM_ENABLE)
        RedrawWindow(edit,nullptr,nullptr,RDW_INVALIDATE|RDW_FRAME);
    return result;
}

void paint_dialog_label(HWND label,HDC dc,const Context& ui,ToolIcon icon,Type type) noexcept {
    RECT area{};
    GetClientRect(label,&area);
    const auto& c=ui.colors();
    const auto foreground=IsWindowEnabled(label)?c.text:c.disabledText;
    wchar_t caption[128]{};
    GetWindowTextW(label,caption,int(std::size(caption)));
    fill(dc,area,c.surface);
    const int glyph=ui.px(metrics::commandIcon);
    paint_tool_icon(dc,ui,icon,{0,(area.bottom-glyph)/2},IsWindowEnabled(label)?c.muted:c.disabledText);
    area.left=glyph+ui.px(space::sm);
    const bool hide=(SendMessageW(label,WM_QUERYUISTATE,0,0)&UISF_HIDEACCEL)!=0;
    ui.text(dc,area,caption,type,foreground,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|(hide?DT_HIDEPREFIX:0));
}

constexpr wchar_t dialogLabelIcon[] = L"FW3.Core.DialogLabelIcon";
constexpr wchar_t dialogLabelType[] = L"FW3.Core.DialogLabelType";
LRESULT CALLBACK dialog_label_proc(HWND label,UINT message,WPARAM wp,LPARAM lp,
                                    UINT_PTR id,DWORD_PTR data) noexcept {
    const auto& ui=*reinterpret_cast<const Context*>(data);
    const auto iconValue=reinterpret_cast<UINT_PTR>(GetPropW(label,dialogLabelIcon));
    const auto typeValue=reinterpret_cast<UINT_PTR>(GetPropW(label,dialogLabelType));
    const auto icon=iconValue?static_cast<ToolIcon>(iconValue-1):ToolIcon::none;
    const auto type=typeValue?static_cast<Type>(typeValue-1):Type::body;
    switch(message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc=BeginPaint(label,&paint);
        paint_dialog_label(label,dc,ui,icon,type);
        EndPaint(label,&paint);
        return 0;
    }
    case WM_PRINTCLIENT: paint_dialog_label(label,reinterpret_cast<HDC>(wp),ui,icon,type);return 0;
    case WM_ERASEBKGND:return 1;
    case WM_NCDESTROY:
        RemovePropW(label,dialogLabelIcon);
        RemovePropW(label,dialogLabelType);
        RemoveWindowSubclass(label,dialog_label_proc,id);
        break;
    }
    return DefSubclassProc(label,message,wp,lp);
}

LRESULT paint_dialog_slider(const Context& ui,const NMCUSTOMDRAW& draw) noexcept {
    const auto& c=ui.colors();
    if(draw.dwDrawStage==CDDS_PREPAINT) {
        fill(draw.hdc,draw.rc,c.surface);
        return CDRF_NOTIFYITEMDRAW;
    }
    if(draw.dwDrawStage!=CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    const auto hwnd=draw.hdr.hwndFrom;
    const bool enabled=IsWindowEnabled(hwnd)!=FALSE;
    RECT thumb{};
    SendMessageW(hwnd,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
    const LONG x=(thumb.left+thumb.right)/2, y=(thumb.top+thumb.bottom)/2;
    if(draw.dwItemSpec==TBCD_CHANNEL) {
        auto track=draw.rc;
        track.top=y-ui.px(1);
        track.bottom=y+ui.px(2);
        fill(draw.hdc,track,c.border);
        track.right=std::clamp(x,track.left,track.right);
        fill(draw.hdc,track,enabled?c.accent:c.line);
        return CDRF_SKIPDEFAULT;
    }
    if(draw.dwItemSpec==TBCD_THUMB) {
        const auto brush=GetStockObject(DC_BRUSH);
        const auto fillColor=enabled?(draw.uItemState&CDIS_SELECTED?c.accentPressed:c.accent):c.disabledText;
        const auto oldColor=SetDCBrushColor(draw.hdc,fillColor);
        const auto oldBrush=SelectObject(draw.hdc,brush);
        const auto oldPen=SelectObject(draw.hdc,GetStockObject(NULL_PEN));
        const int radius=ui.px(GetFocus()==hwnd?6:5);
        Ellipse(draw.hdc,x-radius,y-radius,x+radius+1,y+radius+1);
        SelectObject(draw.hdc,oldPen);
        SelectObject(draw.hdc,oldBrush);
        SetDCBrushColor(draw.hdc,oldColor);
        return CDRF_SKIPDEFAULT;
    }
    return CDRF_DODEFAULT;
}
}

static void attach_dialog_field(HWND edit,const Context& ui,const wchar_t* unit,int minimum,int maximum,
                                const wchar_t* label=nullptr,bool tenths=false) noexcept {
    if(!edit) return;
    const DialogField next{&ui,unit,minimum,maximum,0,label,tenths};
    DWORD_PTR existing{};
    if(GetWindowSubclass(edit,dialog_field_proc,subclassId,&existing)) {
        *reinterpret_cast<DialogField*>(existing)=next;
    } else {
        const auto field=new(std::nothrow) DialogField(next);
        if(!field) return;
        if(!SetWindowSubclass(edit,dialog_field_proc,subclassId,reinterpret_cast<DWORD_PTR>(field))) {
            delete field;
            return;
        }
    }
    clear_native_control_edge(edit);
    if(GetWindowFont(edit)==ui.font()) refresh_dialog_field(edit);
    else ui.set_font(edit);
    SendMessageW(edit,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
}

void style_dialog_field(HWND edit,const Context& ui,const wchar_t* unit) noexcept {
    if (GetWindowLongPtrW(edit,GWL_STYLE)&ES_MULTILINE) {
        (void)style_content_frame(edit,ui);
        (void)style_scrollbars(ui,edit);
        ui.set_font(edit);
    } else attach_dialog_field(edit,ui,unit,0,0);
}

void style_dialog_combo(HWND combo,const Context& ui) noexcept {
    if (!combo) return;
    const auto style = GetWindowLongPtrW(combo, GWL_STYLE);
    if ((style & 3) == CBS_DROPDOWNLIST && !(style & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE)))
        SetWindowSubclass(combo, dialog_control_proc, 2, reinterpret_cast<DWORD_PTR>(&ui));
    theme_combo_popup(combo, ui);
}

void style_dialog_number(HWND edit,const Context& ui,const wchar_t* unit,int minimum,int maximum) noexcept {
    attach_dialog_field(edit,ui,unit,minimum,maximum);
}

void style_toolbar_number(HWND edit,const Context& ui,const wchar_t* label,const wchar_t* unit,
                          int minimum,int maximum,bool tenths) noexcept {
    attach_dialog_field(edit,ui,unit,minimum,maximum,label,tenths);
}

void style_toolbar_edit(HWND edit,const Context& ui,const wchar_t* label) noexcept {
    attach_dialog_field(edit,ui,nullptr,0,0,label);
}
void style_dialog_label(HWND label,const Context& ui,ToolIcon icon,Type type) noexcept {
    if(!label || !SetWindowSubclass(label,dialog_label_proc,1,reinterpret_cast<DWORD_PTR>(&ui))) return;
    SetPropW(label,dialogLabelIcon,reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(icon)+1));
    SetPropW(label,dialogLabelType,reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(type)+1));
    InvalidateRect(label,nullptr,FALSE);
}

void layout_dialog_actions(const Context& ui, RECT bounds, std::span<const HWND> leading,
                           std::span<const HWND> trailing) noexcept {
    const auto count = static_cast<LONG>(leading.size() + trailing.size());
    if (!count) return;
    const auto gap = ui.px(space::sm);
    const auto width = std::clamp((bounds.right - bounds.left - (count - 1) * gap) / count,
                                  0L, static_cast<LONG>(ui.px(metrics::dialogActionWidth)));
    const auto top = bounds.bottom - ui.px(metrics::dialogActionHeight);
    for (const auto button : leading) {
        place(button, {bounds.left, top, bounds.left + width, bounds.bottom});
        bounds.left += width + gap;
    }
    for (auto button = trailing.rbegin(); button != trailing.rend(); ++button) {
        place(*button, {bounds.right - width, top, bounds.right, bounds.bottom});
        bounds.right -= width + gap;
    }
}

int details_header_height(const Context& ui) noexcept {
    return std::max(metrics::detailsHeader, ui.body_text_size() + space::sm);
}

void paint_section_header(HDC dc, RECT bounds, const Context& ui, const wchar_t* title, bool filterBand) noexcept {
    if (IsRectEmpty(&bounds)) return;
    const auto& colors = ui.colors();
    fill(dc, bounds, filterBand ? colors.filterBand : colors.subtle);
    fill(dc, {bounds.left, bounds.bottom - ui.px(1), bounds.right, bounds.bottom}, colors.line);
    bounds.left += ui.px(space::sm);
    bounds.right -= ui.px(space::sm);
    ui.text(dc, bounds, title, Type::strong, filterBand ? colors.muted : colors.text,
            DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
}

HICON copy_grayscale_icon(HICON icon) noexcept {
    ICONINFO source{};
    if (!icon || !GetIconInfo(icon, &source)) return nullptr;
    HICON result = nullptr;
    if (!source.hbmColor) {
        result = CopyIcon(icon);
    } else {
        BITMAP shape{};
        const auto dc = CreateCompatibleDC(nullptr);
        if (dc && GetObjectW(source.hbmColor, sizeof(shape), &shape)) {
            BITMAPINFO info{};
            info.bmiHeader.biSize = sizeof(info.bmiHeader);
            info.bmiHeader.biWidth = shape.bmWidth;
            info.bmiHeader.biHeight = -shape.bmHeight;
            info.bmiHeader.biPlanes = 1;
            info.bmiHeader.biBitCount = 32;
            void* data = nullptr;
            if (const auto bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &data, nullptr, 0)) {
                if (GetDIBits(dc, source.hbmColor, 0, static_cast<UINT>(shape.bmHeight),
                              data, &info, DIB_RGB_COLORS) == shape.bmHeight) {
                    auto* color = static_cast<unsigned char*>(data);
                    const auto count = static_cast<size_t>(shape.bmWidth) * shape.bmHeight;
                    for (size_t pixel = 0; pixel < count; ++pixel, color += 4) {
                        const auto gray = static_cast<unsigned char>((19 * color[0] + 183 * color[1] +
                                                                      54 * color[2] + 128) / 256);
                        color[0] = color[1] = color[2] = gray;
                    }
                    auto grayIcon = source;
                    grayIcon.hbmColor = bitmap;
                    result = CreateIconIndirect(&grayIcon);
                }
                DeleteObject(bitmap);
            }
        }
        if (dc) DeleteDC(dc);
        DeleteObject(source.hbmColor);
    }
    if (source.hbmMask) DeleteObject(source.hbmMask);
    return result;
}

static COLORREF paint_icon_frame(HDC dc, RECT area, const Context& ui,
                                 bool selected, bool focused, bool dropTarget, bool favorite) noexcept {
    const auto& colors = ui.colors();
    const auto outline = dropTarget || focused ? colors.focus : selected ? colors.accent : colors.border;
    auto background = dropTarget ? colors.hover : selected ? colors.pressed : colors.subtle;
    if (favorite && !dropTarget && !ui.high_contrast()) {
        background = ui.theme() == Theme::dark
            ? (selected ? RGB(82, 124, 102) : RGB(69, 106, 88))
            : (selected ? RGB(213, 241, 224) : RGB(228, 247, 236));
    }
    paint_rounded_frame(dc, area, background, outline, ui.px(space::md), ui.px(1));
    return background;
}

static void paint_device_glyph(HDC dc, POINT origin, int size, const Context& ui,
                               DeviceKind device, DeviceLogo logo, bool online) noexcept {
    const auto rect = [&](int left, int top, int right, int bottom) -> RECT {
        return {origin.x + MulDiv(left, size, 100), origin.y + MulDiv(top, size, 100),
                origin.x + MulDiv(right, size, 100), origin.y + MulDiv(bottom, size, 100)};
    };
    const auto& colors = ui.colors();
    const auto body = ui.high_contrast() ? colors.text : online ? RGB(20, 55, 68) : colors.muted;
    const auto screen = ui.high_contrast() ? colors.surface : online ? RGB(54, 159, 165) : colors.line;
    const auto shine = ui.high_contrast() ? colors.text : online ? RGB(107, 214, 195) : colors.border;
    const auto detail = ui.high_contrast() ? colors.surface : online ? RGB(197, 247, 223) : colors.surface;
    const auto rounded = [&](RECT bounds, int radius, COLORREF color) {
        fill_rounded(dc, bounds, color, std::max(1, MulDiv(radius, size, 100)));
    };
    const auto screen_panel = [&](RECT bounds, RECT highlight, int radius) {
        rounded(bounds, radius, screen);
        const int saved = SaveDC(dc);
        if (saved) {
            IntersectClipRect(dc, highlight.left, highlight.top, highlight.right, highlight.bottom);
            rounded(bounds, radius, shine);
            RestoreDC(dc, saved);
        }
    };
    if (device == DeviceKind::phone) {
        rounded(rect(20, 0, 80, 100), 10, body);
        screen_panel(rect(25, 11, 75, 85), rect(25, 11, 75, 38), 5);
        rounded(rect(43, 5, 57, 8), 2, detail);
        rounded(rect(40, 91, 60, 94), 2, detail);
    } else {
        rounded(rect(44, 74, 56, 94), 4, body);
        rounded(rect(29, 88, 71, 95), 4, body);
        rounded(rect(0, 8, 100, 79), 9, body);
        screen_panel(rect(5, 13, 95, 68), rect(5, 13, 95, 32), 5);
        rounded(rect(48, 73, 52, 76), 2, detail);
    }
    if (size >= 24) {
        const auto ink = online && !ui.high_contrast() ? RGB(20, 55, 68) : colors.text;
        const auto paper = online && !ui.high_contrast() ? RGB(244, 253, 251) : colors.surface;
        const auto gold = online && !ui.high_contrast() ? RGB(255, 196, 71) : colors.text;
        const auto ellipse = [&](RECT bounds, COLORREF color) {
            if (const auto brush = CreateSolidBrush(color)) {
                const auto previous = SelectObject(dc, brush);
                const auto pen = SelectObject(dc, GetStockObject(NULL_PEN));
                Ellipse(dc, bounds.left, bounds.top, bounds.right, bounds.bottom);
                SelectObject(dc, pen);
                SelectObject(dc, previous);
                DeleteObject(brush);
            }
        };
        if (logo == DeviceLogo::windows) {
            const auto panes = online && !ui.high_contrast() ? RGB(232, 255, 251) : colors.text;
            for (const auto bounds : {rect(35, 26, 48, 39), rect(51, 26, 64, 39),
                                      rect(35, 42, 48, 55), rect(51, 42, 64, 55)})
                rounded(bounds, 1, panes);
        } else if (logo == DeviceLogo::linux) {
            ellipse(rect(34, 34, 66, 61), ink);
            ellipse(rect(39, 22, 61, 48), ink);
            ellipse(rect(40, 38, 60, 59), paper);
            ellipse(rect(43, 28, 49, 36), paper);
            ellipse(rect(51, 28, 57, 36), paper);
            ellipse(rect(45, 35, 55, 40), gold);
            ellipse(rect(32, 55, 47, 61), gold);
            ellipse(rect(53, 55, 68, 61), gold);
        } else if (logo == DeviceLogo::android) {
            const auto green = online && !ui.high_contrast() ? RGB(184, 237, 120) : colors.text;
            ellipse(rect(34, 37, 66, 61), green);
            rounded(rect(34, 45, 66, 59), 5, green);
            rounded(rect(37, 32, 40, 43), 2, green);
            rounded(rect(60, 32, 63, 43), 2, green);
            ellipse(rect(41, 45, 46, 50), ink);
            ellipse(rect(54, 45, 59, 50), ink);
        }
    }
}

void paint_device_tile(HDC dc, RECT area, const Context& ui, DeviceKind device, bool online,
                       bool selected, bool focused, bool dropTarget, bool favorite, bool hasGames, DeviceLogo logo) noexcept {
    const auto background = paint_icon_frame(dc, area, ui, selected, focused, dropTarget, favorite);
    const int size = MulDiv(static_cast<int>(std::min(area.right - area.left, area.bottom - area.top)), 70, 100);
    if (size < 8) return;
    if (size < 24) logo = DeviceLogo::none;
    const POINT origin{(area.left + area.right - size) / 2, (area.top + area.bottom - size) / 2};
    struct Raster {
        HDC dc = CreateCompatibleDC(nullptr);
        ToolIconBitmap bitmap;
        int size{};
        ~Raster() { if (dc) DeleteDC(dc); }
    };
    thread_local Raster raster;
    constexpr int samples = 3;
    const int sampled = samples * size;
    bool painted{};
    if (raster.dc && size <= 512) {
        if (raster.size != sampled) raster.size = raster.bitmap.resize(sampled) ? sampled : 0;
        if (raster.size) {
            const auto oldBitmap = SelectObject(raster.dc, raster.bitmap.handle);
            if (oldBitmap && oldBitmap != HGDI_ERROR) {
                fill(raster.dc, {0, 0, sampled, sampled}, background);
                paint_device_glyph(raster.dc, {}, sampled, ui, device, logo, online);
                const auto previousMode = SetStretchBltMode(dc, HALFTONE);
                POINT previousOrigin{};
                SetBrushOrgEx(dc, 0, 0, &previousOrigin);
                painted = StretchBlt(dc, origin.x, origin.y, size, size, raster.dc, 0, 0, sampled, sampled, SRCCOPY);
                SetBrushOrgEx(dc, previousOrigin.x, previousOrigin.y, nullptr);
                if (previousMode) SetStretchBltMode(dc, previousMode);
                SelectObject(raster.dc, oldBitmap);
            }
        }
    }
    if (!painted) paint_device_glyph(dc, origin, size, ui, device, logo, online);
    if (hasGames) {
        const auto& colors = ui.colors();
        const auto right = area.right - ui.px(space::xs), bottom = area.bottom - ui.px(space::xs);
        const int side = ui.px(metrics::compactToolbarControl);
        const RECT badge{right - side, bottom - side, right, bottom};
        paint_rounded_frame(dc, badge, colors.surface, colors.border, ui.px(metrics::controlCorner), ui.px(1));
        const int inset = ui.px(space::xs);
        paint_tool_icon(dc, ui, ToolIcon::play, {badge.left + inset, badge.top + inset}, colors.accent);
    }
}

DeviceTileRows device_tile_rows(RECT icon, const Context& ui) noexcept {
    constexpr int rowHeight = 22;
    const auto row = [&](int index) {
        const int offset = space::sm + index * (rowHeight + space::xs);
        return RECT{icon.left, icon.bottom + ui.px(offset), icon.right, icon.bottom + ui.px(offset + rowHeight)};
    };
    return {row(0), row(1), row(2), row(3)};
}

void paint_device_tile_row(HDC dc, RECT area, const Context& ui, const wchar_t* label,
                           const wchar_t* value, bool enabled) noexcept {
    const auto& colors = ui.colors();
    const auto face = !value && enabled && !ui.high_contrast()
        ? soft_outline(ui, colors.surface, RGB(107, 214, 195), ui.theme() == Theme::dark ? 20 : 22) : colors.surface;
    paint_device_tile_row_face(dc, area, ui, face, soft_outline(ui, face, colors.border, 76));
    InflateRect(&area, -ui.px(space::sm), 0);
    constexpr UINT flags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX;
    const auto text = enabled ? colors.text : colors.muted;
    if (!value) {
        ui.text(dc, area, label, Type::strong, text, flags | DT_CENTER);
        return;
    }
    auto labelArea = area;
    auto valueArea = area;
    valueArea.left = std::min(valueArea.right, area.left + ui.px(66));
    labelArea.right = valueArea.left;
    ui.text(dc, labelArea, label, Type::caption, text, flags);
    ui.text(dc, valueArea, value, Type::caption, colors.muted, flags | DT_RIGHT);
}

void paint_status_bar(HDC dc, RECT bounds, const Context& ui) noexcept {
    fill(dc, bounds, ui.colors().subtle);
    fill(dc, {bounds.left, bounds.top, bounds.right, bounds.top + ui.px(1)}, ui.colors().line);
}

HBRUSH status_bar_colors(const Context& ui,HDC dc) noexcept {
    const auto& colors = ui.colors();
    SetTextColor(dc,colors.text);
    SetBkColor(dc,colors.subtle);
    SetDCBrushColor(dc,colors.subtle);
    return static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
}

HBRUSH document_edit_colors(HDC dc) noexcept {
    SetTextColor(dc, light.text);
    SetBkColor(dc, documentPaper);
    return static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH));
}

void match_dialog_combo_height(HWND combo,HWND field) noexcept {
    RECT a{},b{};
    if(!GetWindowRect(combo,&a) || !GetWindowRect(field,&b)) return;
    const auto item=SendMessageW(combo,CB_GETITEMHEIGHT,WPARAM(-1),0);
    const auto adjusted=item+(b.bottom-b.top)-(a.bottom-a.top);
    if(item!=CB_ERR && adjusted>0 && adjusted!=item)
        SendMessageW(combo,CB_SETITEMHEIGHT,WPARAM(-1),adjusted);
}

void align_dialog_slider(HWND slider,HWND field) noexcept {
    RECT bounds{},target{},thumb{};
    const auto parent=GetParent(slider);
    if(!parent || !GetWindowRect(slider,&bounds) || !GetWindowRect(field,&target)) return;
    SendMessageW(slider,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
    if(IsRectEmpty(&thumb)) return;
    POINT center{0,(thumb.top+thumb.bottom)/2};
    ClientToScreen(slider,&center);
    POINT origin{bounds.left,bounds.top+(target.top+target.bottom)/2-center.y};
    ScreenToClient(parent,&origin);
    SetWindowPos(slider,nullptr,origin.x,origin.y,0,0,SWP_NOSIZE|SWP_NOZORDER|SWP_NOACTIVATE);
}


void set_tool_button_active(HWND control, bool active) noexcept {
    if ((GetPropW(control, toolActiveProperty) != nullptr) == active) return;
    if (active) SetPropW(control, toolActiveProperty, reinterpret_cast<HANDLE>(1));
    else RemovePropW(control, toolActiveProperty);
    if (active && has_bar(button_label(control))) {
        const auto tag = reinterpret_cast<UINT_PTR>(GetPropW(control,toolButtonProperty));
        DWORD_PTR ref{};
        if (GetWindowSubclass(control,tool_button_proc,tag-1,&ref))
            slide_bar(control,button_label(control),*reinterpret_cast<const Context*>(ref));
    }
    InvalidateRect(control, nullptr, FALSE);
}

void set_tool_button_swatch(HWND control,DWORD argb) noexcept {
    if(DWORD(reinterpret_cast<UINT_PTR>(GetPropW(control,toolSwatchProperty)))==argb) return;
    if(argb) SetPropW(control,toolSwatchProperty,reinterpret_cast<HANDLE>(UINT_PTR(argb)));
    else RemovePropW(control,toolSwatchProperty);
    InvalidateRect(control,nullptr,FALSE);
}

void paint_color_swatch(HDC dc,RECT area,const Context& ui,DWORD argb) noexcept {
    const unsigned a=argb>>24;
    const auto mixed=[&](unsigned gray) {
        const auto channel=[&](unsigned shift){return (((argb>>shift)&255)*a+gray*(255-a)+127)/255;};
        return RGB(channel(16),channel(8),channel(0));
    };
    if(a==255) fill(dc,area,mixed(0));
    else {
        const int step=std::max(1,ui.px(5));
        const COLORREF colors[]{mixed(230),mixed(151)};
        for(int y=area.top;y<area.bottom;y+=step)
            for(int x=area.left;x<area.right;x+=step)
                fill(dc,{x,y,std::min(area.right,LONG(x+step)),std::min(area.bottom,LONG(y+step))},
                    colors[(((x-area.left)/step)+((y-area.top)/step))&1]);
    }
    frame(dc,area,ui.colors().border,ui.px(1));
}

void paint_toolbar_separator(HDC dc, RECT row, const Context& ui, int x) noexcept {
    const int size = ui.px(1);
    const LONG center = row.top + (row.bottom - row.top) / 2;
    for (int offset = -6; offset <= 6; offset += 3) {
        const LONG y = center + ui.px(offset);
        fill(dc, {x, y, x + size, y + size}, ui.colors().border);
    }
}

RECT floating_toolbar_bounds(RECT viewport,POINT anchor,SIZE size,const Context& ui,bool followAnchor,
                             const RECT* avoid) noexcept {
    const int margin=ui.px(space::xs),gap=ui.px(space::md);
    InflateRect(&viewport,-margin,-margin);
    if(size.cx>viewport.right-viewport.left||size.cy>viewport.bottom-viewport.top) return {};
    const auto place=[&](LONG x,LONG y) {
        x=std::clamp(x,viewport.left,viewport.right-size.cx);
        y=std::clamp(y,viewport.top,viewport.bottom-size.cy);
        return RECT{x,y,x+size.cx,y+size.cy};
    };
    if(followAnchor&&avoid) {
        const RECT candidates[]{
            place(anchor.x,avoid->bottom+gap),place(anchor.x,avoid->top-gap-size.cy),
            place(avoid->right+gap,avoid->top),place(avoid->left-gap-size.cx,avoid->top)
        };
        const auto overlap=[&](const RECT& panel) {
            RECT area{};
            return IntersectRect(&area,&panel,avoid)?int64_t(area.right-area.left)*(area.bottom-area.top):0;
        };
        return *std::min_element(std::begin(candidates),std::end(candidates),
            [&](const RECT& a,const RECT& b){return overlap(a)<overlap(b);});
    }
    const LONG preferred=!followAnchor?anchor.y:
        anchor.y+gap+size.cy<=viewport.bottom?anchor.y+gap:anchor.y-gap-size.cy;
    return place(anchor.x,preferred);
}

void paint_floating_toolbar(HDC dc,RECT area,const Context& ui,const wchar_t* title,int actionsWidth) noexcept {
    const auto& colors=ui.colors();
    const int header=ui.px(metrics::floatingToolbarHeader);
    fill(dc,area,colors.surface);
    fill(dc,{area.left,area.top,area.right,area.top+header},colors.subtle);
    fill(dc,{area.left,area.top+header-ui.px(1),area.right,area.top+header},colors.line);
    ui.text(dc,{area.left+ui.px(space::sm),area.top,area.right-actionsWidth-ui.px(space::xs),area.top+header},
        title,Type::strong,colors.text,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS|DT_NOPREFIX);
    frame(dc,area,colors.border,ui.px(1));
}

void paint_toolbar(HDC dc, RECT area, const Context& ui, std::initializer_list<int> separators,
                   bool bottomDocked) noexcept {
    if (IsRectEmpty(&area)) return;
    const auto& c = ui.colors();
    fill(dc, area, c.subtle);
    const LONG y = bottomDocked ? area.top : area.bottom - ui.px(1);
    fill(dc, {area.left, y, area.right, y + ui.px(1)}, c.line);
    for (const auto x : separators) paint_toolbar_separator(dc, area, ui, x);
}

namespace {
class PopupAppearance {
    struct Row {
        HMENU menu;
        UINT index, originalType;
        ULONG_PTR originalData;
        bool submenu;
        const MenuIcon* icon;
        DWORD swatch;
        std::wstring label, shortcut;
        LONG shortcutWidth{};
    };
    struct Background { HMENU menu; HBRUSH previous; };
    HWND owner_;
    const Context& ui_;
    HBRUSH brush_;
    std::span<const MenuIcon> icons_;
    std::span<const MenuSwatch> swatches_;
    std::list<Row> rows_;
    std::list<Background> backgrounds_;

    Row* find_row(ULONG_PTR data) noexcept {
        for (auto& row : rows_) {
            if (reinterpret_cast<ULONG_PTR>(&row) == data) return &row;
        }
        return nullptr;
    }

    LRESULT mnemonic(HMENU menu, wchar_t key) const noexcept {
        int matches = 0, first = -1, next = -1;
        bool afterHighlight = false;
        for (const auto& row : rows_) {
            if (row.menu != menu || (row.originalType & MFT_SEPARATOR)) continue;
            const UINT state = GetMenuState(menu, row.index, MF_BYPOSITION);
            if (state == UINT(-1) || (state & (MF_DISABLED | MF_GRAYED))) continue;
            const wchar_t* mark = row.label.c_str();
            while ((mark = std::wcschr(mark, L'&')) && mark[1] == L'&') mark += 2;
            if (mark && mark[1] && CompareStringOrdinal(mark + 1, 1, &key, 1, TRUE) == CSTR_EQUAL) {
                const int index = static_cast<int>(row.index);
                if (first < 0) first = index;
                if (afterHighlight && next < 0) next = index;
                ++matches;
            }
            if (state & MF_HILITE) afterHighlight = true;
        }
        if (!matches) return 0;
        return MAKELRESULT(next < 0 ? first : next, matches == 1 ? MNC_EXECUTE : MNC_SELECT);
    }

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                       UINT_PTR, DWORD_PTR ref) noexcept {
        auto& popup = *reinterpret_cast<PopupAppearance*>(ref);
        if (message == WM_MENUCHAR) {
            if (const auto result = popup.mnemonic(reinterpret_cast<HMENU>(lp), static_cast<wchar_t>(LOWORD(wp))))
                return result;
        }
        if (!wp && lp && message == WM_MEASUREITEM) {
            auto& item = *reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            if (item.CtlType == ODT_MENU) {
                if (const auto row = popup.find_row(item.itemData)) {
                    popup.measure(item,*row);
                    return TRUE;
                }
            }
        }
        if (!wp && lp && message == WM_DRAWITEM) {
            const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (item.CtlType == ODT_MENU) {
                if (const auto row = popup.find_row(item.itemData)) {
                    popup.draw(item,*row);
                    return TRUE;
                }
            }
        }
        return DefSubclassProc(window, message, wp, lp);
    }

    void measure(MEASUREITEMSTRUCT& item, Row& row) const noexcept {
        item.itemHeight = ui_.px(row.originalType & MFT_SEPARATOR ? 9 : 26);
        item.itemWidth = ui_.px(92);
        if (row.originalType & MFT_SEPARATOR) return;
        if (const auto dc = GetDC(owner_)) {
            const auto font = SelectObject(dc, ui_.font());
            RECT label{}, shortcut{};
            DrawTextW(dc, row.label.c_str(), -1, &label, DT_CALCRECT | DT_SINGLELINE);
            DrawTextW(dc, row.shortcut.c_str(), -1, &shortcut, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            row.shortcutWidth = shortcut.right;
            const int padding = 2 * space::xl + (row.shortcut.empty() ? 0 : space::md) +
                ((row.icon || row.swatch) ? 20 : 0);
            const LONG width = label.right + row.shortcutWidth + ui_.px(padding);
            item.itemWidth = static_cast<UINT>(std::max<LONG>(item.itemWidth, width));
            SelectObject(dc, font);
            ReleaseDC(owner_, dc);
        }
    }

    void draw(const DRAWITEMSTRUCT& item, const Row& row) const noexcept {
        const auto& c = ui_.colors();
        const auto area = item.rcItem;
        const auto dc = item.hDC;
        const bool selected = (item.itemState & ODS_SELECTED) != 0;
        const bool disabled = (item.itemState & (ODS_DISABLED | ODS_GRAYED)) != 0;
        const auto color = disabled ? c.disabledText : c.text;
        fill(dc,area,c.surface);
        if (row.originalType & MFT_SEPARATOR) {
            const LONG y = (area.top + area.bottom) / 2;
            fill(dc, {area.left + ui_.px(8), y, area.right - ui_.px(8), y + ui_.px(1)}, c.line);
            return;
        }
        if (selected) {
            auto highlight = area;
            InflateRect(&highlight,-ui_.px(2),-ui_.px(1));
            fill_rounded(dc,highlight,c.hover,ui_.px(metrics::controlCorner));
        }
        const auto inset = ui_.px(24);
        const RECT text{area.left + inset + ((row.icon || row.swatch) ? ui_.px(20) : 0),
            area.top, area.right - inset, area.bottom};
        auto label = text;
        if (!row.shortcut.empty()) label.right = std::max(label.left,label.right-row.shortcutWidth-ui_.px(space::md));
        ui_.text(dc,label,row.label.c_str(),Type::body,color,DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS |
                 ((item.itemState & ODS_NOACCEL) ? DT_HIDEPREFIX : 0));
        if (!row.shortcut.empty())
            ui_.text(dc,text,row.shortcut.c_str(),Type::body,disabled ? c.disabledText : c.muted,
                     DT_SINGLELINE | DT_VCENTER | DT_RIGHT | DT_NOPREFIX);
        const LONG y = (area.top + area.bottom) / 2;
        if (row.swatch) {
            const auto left = area.left + inset;
            paint_color_swatch(dc,{left,y-ui_.px(7),left+ui_.px(14),y+ui_.px(7)},ui_,row.swatch);
        } else if (row.icon) paint_tool_icon(dc,ui_,row.icon->icon,{area.left+inset,y-ui_.px(8)},color);
        if (item.itemState & ODS_CHECKED) {
            ui_.text(dc, {area.left, area.top, area.left + inset, area.bottom},
                     row.originalType & MFT_RADIOCHECK ? L"●" : L"✓", Type::body, color,
                     DT_SINGLELINE | DT_VCENTER | DT_CENTER | DT_NOPREFIX);
        }
        if (row.submenu && ui_.theme() == Theme::dark && !selected) {
            // Windows paints its dark submenu glyph after WM_DRAWITEM.
            const auto pen = SelectObject(dc, GetStockObject(NULL_PEN));
            const auto brush = SelectObject(dc, GetStockObject(DC_BRUSH));
            const auto previous = SetDCBrushColor(dc, c.muted);
            RoundRect(dc, area.right - ui_.px(17), y - ui_.px(7),
                      area.right - ui_.px(3), y + ui_.px(7), ui_.px(4), ui_.px(4));
            SetDCBrushColor(dc, previous);
            SelectObject(dc, brush);
            SelectObject(dc, pen);
        }
    }

public:
    PopupAppearance(HWND owner,const Context& ui,std::span<const MenuIcon> icons,
                    std::span<const MenuSwatch> swatches) noexcept
        : owner_(owner),ui_(ui),brush_(CreateSolidBrush(ui.colors().surface)),icons_(icons),swatches_(swatches) {}
    ~PopupAppearance() {
        RemoveWindowSubclass(owner_, procedure, reinterpret_cast<UINT_PTR>(this));
        for (const auto& row : rows_) {
            MENUITEMINFOW info{sizeof(info)};
            info.fMask = MIIM_FTYPE | MIIM_DATA;
            info.fType = row.originalType;
            info.dwItemData = row.originalData;
            SetMenuItemInfoW(row.menu, row.index, TRUE, &info);
        }
        for (const auto& background : backgrounds_) {
            MENUINFO info{sizeof(info), MIM_BACKGROUND};
            info.hbrBack = background.previous;
            SetMenuInfo(background.menu, &info);
        }
        if (brush_) DeleteObject(brush_);
    }
    bool attach(HMENU menu) {
        MENUINFO background{sizeof(background), MIM_BACKGROUND};
        if (brush_ && GetMenuInfo(menu, &background)) {
            backgrounds_.push_back({menu, background.hbrBack});
            background.hbrBack = brush_;
            SetMenuInfo(menu, &background);
        }
        const int count = GetMenuItemCount(menu);
        for (int i = 0; i < count; ++i) {
            wchar_t caption[512]{};
            MENUITEMINFOW info{sizeof(info)};
            info.fMask = MIIM_STRING | MIIM_FTYPE | MIIM_SUBMENU | MIIM_DATA | MIIM_ID;
            info.dwTypeData = caption;
            info.cch = static_cast<UINT>(std::size(caption));
            if (!GetMenuItemInfoW(menu, i, TRUE, &info) || (info.fType & MFT_OWNERDRAW)) continue;
            std::wstring label(caption), shortcut;
            if (const auto tab = label.find(L'\t'); tab != std::wstring::npos) {
                shortcut = label.substr(tab + 1);
                label.resize(tab);
            }
            const auto icon = std::find_if(icons_.begin(), icons_.end(), [&](const MenuIcon& item) {
                return item.command == info.wID;
            });
            const auto swatch = std::ranges::find(swatches_,info.wID,&MenuSwatch::command);
            rows_.push_back({menu, static_cast<UINT>(i), info.fType, info.dwItemData,
                             info.hSubMenu != nullptr, icon == icons_.end() ? nullptr : &*icon,
                             swatch == swatches_.end() ? 0 : swatch->argb,
                             std::move(label), std::move(shortcut)});
            info.fMask = MIIM_FTYPE | MIIM_DATA;
            info.fType |= MFT_OWNERDRAW;
            info.dwItemData = reinterpret_cast<ULONG_PTR>(&rows_.back());
            if (!SetMenuItemInfoW(menu, i, TRUE, &info)) return false;
            if (info.hSubMenu && !attach(info.hSubMenu)) return false;
        }
        return true;
    }
    bool listen() noexcept {
        return SetWindowSubclass(owner_, procedure, reinterpret_cast<UINT_PTR>(this),
                                 reinterpret_cast<DWORD_PTR>(this)) != FALSE;
    }
};
}

static UINT track_menu(const Context& ui,HMENU menu,UINT flags,int x,int y,HWND owner,
                       std::span<const MenuIcon> icons,std::span<const MenuSwatch> swatches,HWND trigger) noexcept {
    const auto source = std::exchange(commandButton,nullptr);
    const auto track=[&]() -> UINT {
        if (!ui.high_contrast()) {
            try {
                PopupAppearance popup(owner,ui,icons,swatches);
                if (popup.attach(menu) && popup.listen())
                    return TrackPopupMenuEx(menu, flags | TPM_RETURNCMD, x, y, owner, nullptr);
            } catch (...) {}
        }
        return TrackPopupMenuEx(menu, flags | TPM_RETURNCMD, x, y, owner, nullptr);
    };
    const auto selected=track();
    commandButton = source;
    if (!selected && (source || trigger)) {
        // The native loop leaves the dismissing press queued. Only consume the
        // first press on the invoking button or its temporary replacement.
        MSG pending{};
        wchar_t kind[16]{};
        if (PeekMessageW(&pending,nullptr,WM_LBUTTONDOWN,WM_LBUTTONDBLCLK,PM_NOREMOVE) &&
            pending.hwnd && (pending.hwnd == source || (pending.hwnd == trigger &&
                GetClassNameW(trigger,kind,static_cast<int>(std::size(kind))) && !lstrcmpiW(kind,WC_BUTTONW))) &&
            (pending.message == WM_LBUTTONDOWN || pending.message == WM_LBUTTONDBLCLK)) {
            RECT client{};
            const POINT point{GET_X_LPARAM(pending.lParam),GET_Y_LPARAM(pending.lParam)};
            if (GetClientRect(pending.hwnd,&client) && PtInRect(&client,point))
                PeekMessageW(&pending,pending.hwnd,pending.message,pending.message,PM_REMOVE);
        }
    }
    return selected;
}

UINT track_popup_menu(const Context& ui, HMENU menu, UINT flags, int x, int y, HWND owner,
                      std::initializer_list<MenuIcon> icons, HWND trigger) noexcept {
    return track_menu(ui,menu,flags,x,y,owner,{icons.begin(),icons.size()},{},trigger);
}

UINT track_popup_menu_swatches(const Context& ui,HMENU menu,UINT flags,int x,int y,HWND owner,
                               std::span<const MenuSwatch> swatches,HWND trigger) noexcept {
    return track_menu(ui,menu,flags,x,y,owner,{},swatches,trigger);
}

DWORD read_setting(const wchar_t* key, const wchar_t* name, DWORD fallback) noexcept {
    DWORD value{}, size = sizeof(value);
    return data::read(key, name, &value, size) && size == sizeof(value)
        ? value : fallback;
}

bool write_setting(const wchar_t* key, const wchar_t* name, DWORD value) noexcept {
    return data::write(key, name, &value, sizeof(value));
}

bool read_setting_data(const wchar_t* key, const wchar_t* name, void* data, DWORD size) noexcept {
    DWORD bytes = size;
    return fw3::data::read(key, name, data, bytes) && bytes == size;
}

bool write_setting_data(const wchar_t* key, const wchar_t* name, const void* data, DWORD size) noexcept {
    return fw3::data::write(key, name, data, size);
}

bool read_setting_text(const wchar_t* key, const wchar_t* name, wchar_t* value, DWORD size) noexcept {
    return data::read(key, name, value, size) && size >= sizeof(wchar_t) && size % sizeof(wchar_t) == 0 &&
           value[size / sizeof(wchar_t) - 1] == L'\0';
}

bool write_setting_text(const wchar_t* key, const wchar_t* name, const wchar_t* value) noexcept {
    const auto length = wcslen(value);
    return length < MAXDWORD / sizeof(wchar_t) &&
           data::write(key, name, value, static_cast<DWORD>((length + 1) * sizeof(wchar_t)));
}

namespace {
struct WindowState {
    std::wstring profile;
    WINDOWPLACEMENT beforeFullscreen{};
    bool maximizeOnShow{};
    bool shown{};

    void save(HWND window) const noexcept {
        if (!shown) return;
        auto placement = beforeFullscreen;
        if (!placement.length) {
            placement.length = sizeof(placement);
            if (!GetWindowPlacement(window, &placement)) return;
        }
        if (placement.flags & WPF_RESTORETOMAXIMIZED) placement.showCmd = SW_SHOWMAXIMIZED;
        if (!IsRectEmpty(&placement.rcNormalPosition))
            write_setting_data(profile.c_str(), L"WindowPlacement", &placement, sizeof(placement));
    }
};

LRESULT CALLBACK placement_proc(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    auto& state = *reinterpret_cast<WindowState*>(data);
    if (message == WM_STYLECHANGING && static_cast<int>(wp) == GWL_STYLE) {
        const auto& style = *reinterpret_cast<const STYLESTRUCT*>(lp);
        if ((style.styleOld & WS_CAPTION) && !(style.styleNew & WS_CAPTION)) {
            WINDOWPLACEMENT normal{sizeof(normal)};
            if (GetWindowPlacement(window, &normal)) {
                if (!state.shown && state.maximizeOnShow) normal.showCmd = SW_SHOWMAXIMIZED;
                state.beforeFullscreen = normal;
            }
        } else if (style.styleNew & WS_CAPTION) {
            state.beforeFullscreen = {};
        }
    } else if (message == WM_WINDOWPOSCHANGED) {
        const auto flags = reinterpret_cast<const WINDOWPOS*>(lp)->flags;
        if (flags & SWP_SHOWWINDOW) state.shown = true;
        if (flags & SWP_HIDEWINDOW) {
            state.save(window);
            state.shown = false;
        }
    } else if (message == WM_DESTROY || (message == WM_ENDSESSION && wp)) {
        state.save(window);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(window, placement_proc, id);
        delete &state;
    }
    return DefSubclassProc(window, message, wp, lp);
}

WindowState* window_state(HWND window) noexcept {
    DWORD_PTR data{};
    GetWindowSubclass(window, placement_proc, 0, &data);
    return reinterpret_cast<WindowState*>(data);
}
}

void flush_window_placement(HWND window) noexcept {
    if (const auto state = window_state(window)) state->save(window);
}

int prepare_window(HWND window, const wchar_t* profile, int show) noexcept {
    ipc::prepare(window);
    if (!window || !profile || !*profile || window_state(window)) return show;
    auto state = std::unique_ptr<WindowState>(new (std::nothrow) WindowState);
    if (!state) return show;
    try { state->profile = profile; } catch (...) { return show; }
    if (!SetWindowSubclass(window, placement_proc, 0, reinterpret_cast<DWORD_PTR>(state.get()))) return show;
    auto* attached = state.release();
    WINDOWPLACEMENT placement{};
    if (!read_setting_data(profile, L"WindowPlacement", &placement, sizeof(placement)) ||
        placement.length != sizeof(placement) || IsRectEmpty(&placement.rcNormalPosition)) return show;
    const auto maximized = placement.showCmd == SW_SHOWMAXIMIZED;
    attached->maximizeOnShow = maximized;
    placement.showCmd = SW_HIDE;
    placement.flags = 0;
    if (!SetWindowPlacement(window, &placement)) return show;
    return maximized && (show == SW_SHOWDEFAULT || show == SW_SHOWNORMAL || show == SW_SHOW)
        ? SW_SHOWMAXIMIZED : show;
}

void show_window(HWND window, const wchar_t* profile, int show) noexcept {
    if (!window) return;
    const bool first = !window_state(window) && !IsWindowVisible(window);
    const int command = prepare_window(window, profile, show);
    // Skip only the initial desktop entrance effect. Keep minimize/restore and
    // subsequent tray shows under the normal window manager policy.
    const bool opening = first && (command == SW_SHOW || command == SW_SHOWNORMAL ||
                                   command == SW_SHOWDEFAULT || command == SW_SHOWMAXIMIZED);
    const BOOL disable = TRUE, enable = FALSE;
    const bool changed = opening && SUCCEEDED(DwmSetWindowAttribute(window,
        DWMWA_TRANSITIONS_FORCEDISABLED, &disable, sizeof(disable)));
    const bool wasVisible = ShowWindow(window, command) != FALSE;
    if (changed)
        DwmSetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &enable, sizeof(enable));
    // Drain the initial damage together, before queued work can delay child paints.
    if (!wasVisible && IsWindowVisible(window) && !IsIconic(window))
        RedrawWindow(window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void ToolbarLayout::attach(HWND owner, const Context& ui, const wchar_t* settingsKey) noexcept {
    key_ = settingsKey;
    file_ = nullptr;
    attach_impl(owner, ui);
}

void ToolbarLayout::attach_file(HWND owner, const Context& ui, const wchar_t* settingsFile, DWORD defaultPosition) noexcept {
    file_ = settingsFile;
    key_ = nullptr;
    layout_.position = std::min(defaultPosition, 1000UL);
    attach_impl(owner, ui);
}

void ToolbarLayout::attach_impl(HWND owner, const Context& ui) noexcept {
    owner_ = owner;
    ui_ = &ui;
    Preference value;
    bool loaded = false;
    if (file_) {
        const auto file = CreateFileW(file_, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (file != INVALID_HANDLE_VALUE) {
            DWORD bytes = 0;
            loaded = ReadFile(file, &value, sizeof(value), &bytes, nullptr) && bytes == sizeof(value);
            CloseHandle(file);
        }
    } else {
        DWORD bytes = sizeof(value);
        if (data::read(key_, L"ToolbarLayout", &value, bytes)) {
            // Both layouts store the position immediately after the saved order.
            constexpr unsigned shortCount = 4;
            if (bytes == (shortCount + 1) * sizeof(DWORD)) {
                value.position = value.order[shortCount];
                value.order[shortCount] = shortCount;
                loaded = std::all_of(value.order, value.order + shortCount,
                                     [](DWORD index) { return index < shortCount; });
            } else loaded = bytes == sizeof(value);
        }
    }
    if (loaded) {
        unsigned seen = 0;
        for (const auto index : value.order) if (index < capacity) seen |= 1u << index;
        if (seen == (1u << capacity) - 1 && value.position <= 1000) layout_ = value;
    }
    SetWindowSubclass(owner_, procedure, reinterpret_cast<UINT_PTR>(this), reinterpret_cast<DWORD_PTR>(this));
}

namespace {
constexpr int groupGrip = 13, groupPadding = 2, buttonGap = 4, groupGap = 4;
constexpr ULONGLONG slideDuration = 120, reorderDuration = 180;

RECT interpolate_rect(const RECT& from, const RECT& to, double progress) noexcept {
    const auto interpolate = [progress](LONG a, LONG b) {
        return static_cast<LONG>(std::lround(std::lerp(double(a), double(b), progress)));
    };
    return {interpolate(from.left, to.left), interpolate(from.top, to.top),
            interpolate(from.right, to.right), interpolate(from.bottom, to.bottom)};
}

double smooth_step(double progress) noexcept {
    return progress * progress * (3 - 2 * progress);
}

void enable_toolbar_tooltips(HWND owner, bool enabled) noexcept {
    if (const auto tooltip = reinterpret_cast<HWND>(GetPropW(owner, tooltipsProperty))) {
        if (!enabled) SendMessageW(tooltip, TTM_POP, 0, 0);
        SendMessageW(tooltip, TTM_ACTIVATE, enabled, 0);
    }
}
}

void ToolbarLayout::place(RECT area, std::initializer_list<Group> groups, LONG rowLeft,
                          LONG rowRight, bool bottomDocked, unsigned groupsPerRow) noexcept {
    std::span<const Button> views[capacity];
    size_t count=0;
    for(auto group:groups){
        if(count==capacity)break;
        views[count++]={group.begin(),group.size()};
    }
    place_dynamic(area,{views,count},rowLeft,rowRight,bottomDocked,groupsPerRow);
}

void ToolbarLayout::place_dynamic(RECT area, std::span<const std::span<const Button>> groups,
                                  LONG rowLeft,LONG rowRight,bool bottomDocked,unsigned groupsPerRow) noexcept {
    if (!ui_) return;
    const auto oldArea = occupied_area();
    const bool wasAnimating = frameToken_ != 0;
    stop_animation();
    if (wasAnimating && dragging_ < 0) enable_toolbar_tooltips(owner_, true);
    area_ = area;
    rowLeft_ = rowLeft;
    rowRight_ = rowRight;
    bottomDocked_ = bottomDocked;
    groupsPerRow_ = std::min(groupsPerRow,capacity);
    count_ = IsRectEmpty(&area_) ? 0 : static_cast<unsigned>(std::min<std::size_t>(groups.size(), capacity));
    if (hot_ >= static_cast<int>(count_)) hot_ = -1;
    if (dragging_ >= static_cast<int>(count_)) {
        layout_ = previous_;
        dragging_ = -1;
        if (GetCapture() == owner_) ReleaseCapture();
        enable_toolbar_tooltips(owner_, true);
    }
    if (!count_) {
        rows_ = 1;
        if (!IsRectEmpty(&oldArea)) InvalidateRect(owner_, &oldArea, TRUE);
        return;
    }
    // A full row includes the toolbar separator. Center the controls before
    // expanding their frame, allowing for independently rounded DIP endpoints.
    const LONG height = area_.bottom - area_.top;
    if (std::abs(height - ui_->px(metrics::toolbarRow)) <= 1) {
        const int buttonHeight = ui_->px(metrics::toolbarButton);
        area_.top += (height - buttonHeight) / 2;
        area_.bottom = area_.top + buttonHeight;
    }
    InflateRect(&area_, 0, ui_->px(groupPadding));

    for (unsigned i = 0; i < count_; ++i) {
        const auto group = groups.begin()[i];
        auto& controls = controls_[i];
        controls.count = static_cast<unsigned>(std::min<std::size_t>(group.size(), capacity));
        for (unsigned j = 0; j < controls.count; ++j) {
            const auto button = group.begin()[j];
            if (button.window && button.window != controls.buttons[j].window) {
                const auto style = GetWindowLongPtrW(button.window, GWL_STYLE);
                SetWindowLongPtrW(button.window, GWL_STYLE, style | WS_CLIPSIBLINGS);
            }
            controls.buttons[j] = button;
        }
    }
    calculate_targets();
    std::copy_n(targets_, count_, positions_);
    place_buttons(false, oldArea);
}

int ToolbarLayout::group_overhead(const Context& ui, int visibleItems) noexcept {
    return ui.px(groupGrip) + ui.px(groupPadding) + std::max(0, visibleItems - 1) * ui.px(buttonGap);
}

int ToolbarLayout::group_width(unsigned index) const noexcept {
    const auto& group=controls_[index];
    int result=0,visible=0;
    for(unsigned i=0;i<group.count;++i) {
        if(group.buttons[i].width<=0) continue;
        result+=ui_->px(group.buttons[i].width);
        ++visible;
    }
    return result + group_overhead(*ui_, visible);
}

LONG ToolbarLayout::group_x(unsigned index,int offset) const noexcept {
    const auto& area=positions_[index];
    return area.left + ((groupsPerRow_ || frameToken_)
        ? MulDiv(offset, area.right - area.left, group_width(index)) : offset);
}

std::array<DWORD,ToolbarLayout::capacity> ToolbarLayout::active_order() const noexcept {
    std::array<DWORD,capacity> order{};
    std::copy_if(std::begin(layout_.order),std::end(layout_.order),order.begin(),
                 [this](DWORD index) { return index < count_; });
    return order;
}

void ToolbarLayout::calculate_targets() noexcept {
    std::fill_n(targets_,count_,RECT{});
    if(groupsPerRow_) {
        const auto order = active_order();
        rows_=std::max(1u,(count_+groupsPerRow_-1)/groupsPerRow_);
        for(unsigned row=0;row<rows_;++row) {
            const unsigned begin=row*groupsPerRow_,end=std::min(count_,begin+groupsPerRow_);
            const LONG left=row?rowLeft_:area_.left, right=row?rowRight_:area_.right;
            const int gap=std::min(ui_->px(groupGap),int(std::max(0L,right-left))/int(groupsPerRow_));
            int preferred=0;
            for(unsigned i=begin;i<end;++i) preferred+=group_width(order[i]);
            const int room=std::max(0,int(right-left)-gap*std::max(0,int(end-begin)-1));
            const int fit=std::min(preferred,room);
            const int dy=ui_->px(int(row)*(metrics::toolbarRow)-
                (bottomDocked_?int(rows_-1)*metrics::toolbarRow:0));
            int offset=0;
            for(unsigned i=begin;i<end;++i) {
                const auto index=order[i];
                const LONG x=left+MulDiv(offset,fit,preferred)+LONG(i-begin)*gap;
                offset+=group_width(index);
                targets_[index]={x,area_.top+dy,left+MulDiv(offset,fit,preferred)+LONG(i-begin)*gap,area_.bottom+dy};
            }
        }
        return;
    }
    rows_ = flow_groups(area_,rowLeft_,rowRight_,targets_);
    if (bottomDocked_ && rows_ > 1) {
        const int shift = ui_->px(static_cast<int>(rows_ - 1) * metrics::toolbarRow);
        for (unsigned i = 0; i < count_; ++i)
            if (!IsRectEmpty(&targets_[i])) OffsetRect(&targets_[i], 0, -shift);
    }
}

unsigned ToolbarLayout::rows_for_width(int firstWidth,int followingWidth) const noexcept {
    if (!ui_ || !count_ || groupsPerRow_) return rows_;
    return flow_groups({0,0,firstWidth,0},0,followingWidth,nullptr);
}

unsigned ToolbarLayout::flow_groups(RECT area,LONG rowLeft,LONG rowRight,RECT* targets) const noexcept {
    const auto order = active_order();
    LONG x = area.left;
    if (count_ == 1) {
        const LONG free = std::max(0L, area.right - area.left - group_width(0));
        x += MulDiv(free, layout_.position, 1000);
    }
    unsigned rows = 1;
    LONG limit = area.right;
    for (unsigned i = 0; i < count_; ++i) {
        const auto index = order[i];
        if (!controls_[index].count) continue;
        const auto extent = group_width(index);
        if (rowRight > rowLeft && x+extent>limit && (rows==1||x!=rowLeft)) {
            ++rows;
            x = rowLeft;
            limit = rowRight;
        }
        if (targets) {
            const LONG offset = ui_->px(static_cast<int>(rows - 1) * metrics::toolbarRow);
            targets[index] = {x, area.top + offset, x + extent, area.bottom + offset};
        }
        x += extent + ui_->px(groupGap);
    }
    return rows;
}

void ToolbarLayout::place_buttons(bool immediate, RECT previousArea) const noexcept {
    constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS | SWP_NOREDRAW;
    const int grip = ui_->px(groupGrip), padding = ui_->px(groupPadding), gap = ui_->px(buttonGap);
    for (unsigned i = 0; i < count_; ++i) {
        const auto& area = positions_[i];
        if (area.top >= area.bottom) continue;
        const auto& controls = controls_[i];
        const int naturalWidth = groupsPerRow_ || frameToken_ ? group_width(i) : 0;
        const auto position = [&](int offset) {
            return area.left + (naturalWidth ? MulDiv(offset,area.right - area.left,naturalWidth) : offset);
        };
        int x=grip;
        for (unsigned j = 0; j < controls.count; ++j) {
            const auto button = controls.buttons[j];
            if (button.width <= 0) continue;
            const int width = ui_->px(button.width), height = area.bottom - area.top - 2 * padding;
            if (button.window) {
                const int left = ui_->px(button.inset.left), top = ui_->px(button.inset.top);
                const auto from = position(x+left);
                const auto to = position(x+width-ui_->px(button.inset.right));
                const int innerWidth = std::max(0L,to-from);
                const int innerHeight = std::max(0, height - top - ui_->px(button.inset.bottom));
                const LONG y = area.top + padding + top;
                if (!at_bounds(button.window,GetParent(button.window),{from,y,from+innerWidth,y+innerHeight}))
                    SetWindowPos(button.window,nullptr,from,y,innerWidth,innerHeight,flags);
            }
            x += width + gap;
        }
    }
    redraw(immediate, previousArea);
}

RECT ToolbarLayout::occupied_area() const noexcept {
    RECT dirty{};
    for (unsigned i = 0; i < count_; ++i) {
        UnionRect(&dirty, &dirty, &positions_[i]);
        UnionRect(&dirty, &dirty, &targets_[i]);
    }
    return dirty;
}

void ToolbarLayout::redraw(bool immediate, RECT previousArea) const noexcept {
    auto dirty = occupied_area();
    UnionRect(&dirty, &dirty, &previousArea);
    if (IsRectEmpty(&dirty)) return;
    RedrawWindow(owner_, &dirty, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN |
                                          (immediate ? RDW_UPDATENOW : 0));
}

void ToolbarLayout::stop_animation() noexcept {
    frameToken_ = 0;
}

void ToolbarLayout::start_animation(unsigned movingGroup) noexcept {
    const auto previousRows = rows_;
    const auto oldArea = occupied_area();
    calculate_targets();
    if (rows_ != previousRows) {
        stop_animation();
        std::copy_n(targets_, count_, positions_);
        SendMessageW(owner_, toolbar_rows_changed, 0, 0);
        place_buttons(true, oldArea);
        return;
    }
    if (std::equal(positions_, positions_ + count_, targets_,
                   [](const RECT& current, const RECT& target) { return EqualRect(&current, &target) != FALSE; })) {
        stop_animation();
        return;
    }
    if (animate_ && !frameToken_) {
        const auto token = frame_token();
        if (request_frame(owner_,frame_message(),token)) frameToken_ = token;
    }
    if (!animate_ || !frameToken_) {
        stop_animation();
        std::copy_n(targets_, count_, positions_);
        place_buttons(true, oldArea);
        return;
    }
    std::copy_n(positions_, count_, origin_);
    if (count_ > 1) plan_animation(movingGroup);
    started_ = motion_clock();
}

void ToolbarLayout::plan_animation(unsigned movingGroup) noexcept {
    // Only groups that cross another group or change rows need to fit into a gap.
    // Groups that keep their relative order can slide at full width.
    bool collapse[capacity]{};
    for (unsigned i = 0; i < count_; ++i)
        collapse[i] = i == movingGroup || origin_[i].top != targets_[i].top;
    const auto center = [](const RECT& area) { return std::midpoint(area.left, area.right); };
    for (unsigned i = 0; i < count_; ++i) {
        if (collapse[i] || origin_[i].top == origin_[i].bottom) continue;
        for (unsigned j = 0; j < i; ++j) {
            if (collapse[j] || origin_[j].top != origin_[i].top) continue;
            if ((center(origin_[i]) < center(origin_[j])) != (center(targets_[i]) < center(targets_[j]))) {
                collapse[i] = true;
                break;
            }
        }
    }
    for (unsigned i = 0; i < count_; ++i)
        if (!collapse[i])
            departure_[i] = arrival_[i] = interpolate_rect(origin_[i], targets_[i], 0.5);

    // The exchanging groups pass through zero width between the two phases.
    // Both endpoints of each phase keep the same order within each row.
    const auto gap = [&](unsigned index, const RECT* layout) {
        const auto area = layout[index];
        const auto x = center(area);
        LONG first = rowLeft_ < area_.left ? rowLeft_ : area_.left;
        LONG last = std::max(rowRight_, area_.right);
        for (unsigned i = 0; i < count_; ++i) {
            if (collapse[i] || layout[i].top != area.top || layout[i].top == layout[i].bottom) continue;
            if (layout[i].right <= area.left) first = std::max(first, departure_[i].right);
            else if (layout[i].left >= area.right) last = std::min(last, departure_[i].left);
        }
        const auto edge = std::clamp(x, first, std::max(first, last));
        return RECT{edge, area.top, edge, area.bottom};
    };
    for (unsigned i = 0; i < count_; ++i) {
        if (!collapse[i]) continue;
        departure_[i] = gap(i, origin_);
        arrival_[i] = gap(i, targets_);
    }
}

void ToolbarLayout::animate_frame(bool ready) noexcept {
    const auto oldArea = occupied_area();
    RECT previous[capacity]{};
    std::copy_n(positions_, count_, previous);
    const auto elapsed = elapsed_ms(started_);
    const auto duration = count_ > 1 ? reorderDuration : slideDuration;
    if (!ready || elapsed >= duration || !IsWindowVisible(owner_) ||
        !request_frame(owner_,frame_message(),frameToken_)) {
        stop_animation();
        std::copy_n(targets_, count_, positions_);
    } else if (count_ == 1) {
        const double remaining = 1 - static_cast<double>(elapsed) / duration;
        positions_[0] = interpolate_rect(origin_[0], targets_[0], 1 - remaining * remaining * remaining);
    } else {
        // Ease once across the exchange. Easing each half separately stalls
        // the moving group at zero width and looks like a blink.
        const double progress = smooth_step(static_cast<double>(elapsed) / duration);
        const bool departing = progress < 0.5;
        const double phase = departing ? progress * 2 : (progress - 0.5) * 2;
        for (unsigned i = 0; i < count_; ++i) {
            positions_[i] = departing ? interpolate_rect(origin_[i], departure_[i], phase)
                                      : interpolate_rect(arrival_[i], targets_[i], phase);
        }
    }
    if (!std::equal(previous, previous + count_, positions_, [](const RECT& a, const RECT& b) {
            return EqualRect(&a, &b) != FALSE;
        })) place_buttons(false, oldArea);
    if (!frameToken_ && dragging_ < 0) enable_toolbar_tooltips(owner_, true);
}

RECT ToolbarLayout::group(unsigned index) const noexcept {
    if (!ui_ || index >= count_ || IsRectEmpty(&area_)) return {};
    return positions_[index];
}

RECT ToolbarLayout::item(unsigned groupIndex, unsigned itemIndex) const noexcept {
    const auto area = group(groupIndex);
    if (IsRectEmpty(&area) || itemIndex >= controls_[groupIndex].count) return {};
    int x=ui_->px(groupGrip);
    const auto& buttons = controls_[groupIndex].buttons;
    for (unsigned i = 0; i < itemIndex; ++i)
        if (buttons[i].width > 0) x += ui_->px(buttons[i].width) + ui_->px(buttonGap);
    if (buttons[itemIndex].width <= 0) return {};
    const auto pad = ui_->px(groupPadding);
    return {group_x(groupIndex,x),area.top+pad,group_x(groupIndex,x+ui_->px(buttons[itemIndex].width)),area.bottom-pad};
}

int ToolbarLayout::hit(POINT point) const noexcept {
    for (unsigned i = 0; i < count_; ++i) {
        auto grip = positions_[i];
        if (IsRectEmpty(&grip)) continue;
        grip.right=group_x(i,ui_->px(groupGrip));
        if (PtInRect(&grip, point)) return static_cast<int>(i);
    }
    return -1;
}

int ToolbarLayout::grip_width(const Context& ui) noexcept { return ui.px(groupGrip); }

void ToolbarLayout::paint_grip(HDC dc, RECT area, const Context& ui, COLORREF color) noexcept {
    const LONG dot = ui.px(2);
    const LONG step = ui.px(4);
    if (area.right - area.left < dot || area.bottom - area.top < 2 * step + dot) return;
    const LONG left = area.left + (area.right - area.left - dot + 1) / 2;
    const LONG middle = area.top + (area.bottom - area.top - dot + 1) / 2;
    for (const LONG top : {middle - step, middle, middle + step})
        fill(dc, {left, top, left + dot, top + dot}, color);
}

void ToolbarLayout::paint(HDC dc) const noexcept {
    if (!ui_ || IsRectEmpty(&area_)) return;
    for (unsigned i = 0; i < count_; ++i) {
        const auto& area = positions_[i];
        if (IsRectEmpty(&area)) continue;
        const RECT grip{area.left, area.top, group_x(i, grip_width(*ui_)), area.bottom};
        const auto& colors = ui_->colors();
        const bool dragging = static_cast<int>(i) == dragging_;
        const bool hot = static_cast<int>(i) == hot_;
        if (!dragging && !hot && !ui_->high_contrast()) {
            paint_grip(dc, grip, *ui_, colors.line);
            continue;
        }
        if (!ui_->high_contrast())
            detail::rounded_face(dc, area, *ui_, colors.subtle, dragging ? colors.focus : colors.line,
                                ui_->px(metrics::controlCorner + groupPadding), ui_->px(1));
        if (dragging || hot) {
            const auto inset = ui_->px(1);
            fill_rounded(dc,{area.left + inset,area.top + inset,group_x(i,ui_->px(groupGrip)),area.bottom - inset},
                         dragging ? colors.pressed : colors.hover,ui_->high_contrast() ? 0 : ui_->px(metrics::controlCorner));
        }
        const auto color = dragging ? (ui_->high_contrast() ? colors.onAccent : colors.focus)
                                    : hot ? colors.text : colors.border;
        if (ui_->high_contrast()) frame(dc,area,dragging ? colors.focus : colors.line,ui_->px(1));
        paint_grip(dc, grip, *ui_, color);
    }
}

void ToolbarLayout::set_hot(int group) noexcept {
    if (hot_ == group) return;
    for (const auto index : {hot_,group}) {
        if (index < 0 || static_cast<unsigned>(index) >= count_) continue;
        InvalidateRect(owner_, &positions_[index], FALSE);
    }
    hot_ = group;
    if (hot_ >= 0) {
        TRACKMOUSEEVENT event{sizeof(event),TME_LEAVE,owner_,0};
        TrackMouseEvent(&event);
    }
}

void ToolbarLayout::move(POINT point) noexcept {
    if (point.x == lastPointer_.x && point.y == lastPointer_.y) return;
    lastPointer_ = point;
    const auto x = point.x;
    if (count_ == 1) {
        const auto& group = positions_[0];
        const LONG free = area_.right - area_.left - (group.right - group.left);
        if (free <= 0) return;
        const auto position = static_cast<DWORD>(MulDiv(std::clamp(x - grabOffset_ - area_.left, 0L, free), 1000, free));
        if (position == layout_.position) return;
        layout_.position = position;
    } else {
        auto active = active_order();
        auto* const begin = active.data();
        auto* const end = begin + count_;
        auto* const current = std::find(begin, end, static_cast<DWORD>(dragging_));
        if (current == end) return;
        auto* target = current;
        for (auto* candidate = begin; candidate != end; ++candidate) {
            const auto& slot = targets_[*candidate];
            if (candidate == current || IsRectEmpty(&slot)) continue;
            const bool before = point.y < slot.top ||
                (point.y < slot.bottom && x < (slot.left + slot.right) / 2);
            if (candidate < current && before) { target = candidate; break; }
            if (candidate > current && !before) target = candidate;
        }
        if (target == current) return;
        if (target < current) std::rotate(target,current,current + 1);
        else std::rotate(current,current + 1,target + 1);
        // Reorder the visible slots and keep unavailable groups in their saved slots.
        auto* next = begin;
        for (auto& index : layout_.order) if (index < count_) index = *next++;
    }
    start_animation(static_cast<unsigned>(dragging_));
}

void ToolbarLayout::finish(bool save) noexcept {
    if (dragging_ < 0) return;
    const auto movingGroup = static_cast<unsigned>(dragging_);
    dragging_ = -1;
    if (GetCapture() == owner_) ReleaseCapture();
    if (save) {
        if (layout_.position != previous_.position || !std::equal(std::begin(layout_.order),
                std::end(layout_.order), std::begin(previous_.order))) {
            if (file_) {
                const auto file = CreateFileW(file_, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
                if (file != INVALID_HANDLE_VALUE) {
                    DWORD bytes = 0;
                    WriteFile(file, &layout_, sizeof(layout_), &bytes, nullptr);
                    CloseHandle(file);
                }
            } else {
                write_setting_data(key_, L"ToolbarLayout", &layout_, sizeof(layout_));
            }
        }
    } else {
        layout_ = previous_;
        start_animation(movingGroup);
    }
    redraw(true);
    if (!frameToken_) enable_toolbar_tooltips(owner_, true);
}

LRESULT CALLBACK ToolbarLayout::procedure(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) noexcept {
    auto& bar = *reinterpret_cast<ToolbarLayout*>(ref);
    if (msg >= 0xc000 && msg == frame_message() && wp && wp == bar.frameToken_) {
        bar.animate_frame(lp != 0);
        return 0;
    }
    switch (msg) {
    case WM_SETCURSOR: {
        POINT point{};
        if (bar.dragging_ >= 0 || (LOWORD(lp) == HTCLIENT && GetCursorPos(&point) &&
                ScreenToClient(hwnd, &point) && bar.hit(point) >= 0)) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        if (const int index = bar.hit(point); index >= 0) {
            bar.previous_ = bar.layout_;
            bar.dragging_ = index;
            bar.grabOffset_ = point.x - bar.positions_[index].left;
            bar.lastPointer_ = point;
            enable_toolbar_tooltips(hwnd, false);
            for (unsigned i = 0; i < bar.count_; ++i)
                for (unsigned j = 0; j < bar.controls_[i].count; ++j)
                    RemovePropW(bar.controls_[i].buttons[j].window, toolHotProperty);
            bar.animate_ = !bar.ui_->high_contrast() && client_motion_enabled();
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            SetFocus(hwnd);
            SetCapture(hwnd);
            bar.redraw(true);
            return 0;
        }
        break;
    }
    case WM_MOUSEMOVE:
        if (bar.dragging_ >= 0) { bar.move({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}); return 0; }
        bar.set_hot(bar.hit({GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}));
        break;
    case WM_MOUSELEAVE:
        bar.set_hot(-1);
        break;
    case WM_LBUTTONUP:
        if (bar.dragging_ >= 0) {
            const POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
            bar.move(point);
            bar.finish(true);
            bar.set_hot(bar.hit(point));
            return 0;
        }
        break;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE && bar.dragging_ >= 0) { bar.finish(false); return 0; }
        break;
    case WM_CAPTURECHANGED: case WM_CANCELMODE:
        bar.finish(false);
        bar.set_hot(-1);
        break;
    case WM_NCDESTROY:
        bar.stop_animation();
        RemoveWindowSubclass(hwnd, procedure, id);
        break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void paint_toolbar_field(HDC dc, RECT area, const Context& ui, bool focused, bool searchIcon) noexcept {
    if (IsRectEmpty(&area)) return;
    const auto& c = ui.colors();
    if (!ui.high_contrast()) fill(dc,area,c.subtle);
    paint_control_face(dc,area,ui,c.surface,focused ? c.focus : soft_outline(ui,c.surface,c.border,78));
    if (searchIcon && area.right - area.left >= ui.px(space::sm) + ui.px(metrics::commandIcon))
        paint_tool_icon(dc,ui,ToolIcon::search,{area.left + ui.px(space::sm),
            (area.top + area.bottom - ui.px(metrics::commandIcon)) / 2}, focused ? c.focus : c.muted);
}

RECT toolbar_field_resize_grip(const Context& ui, RECT field) noexcept {
    const int size = ui.px(metrics::toolbarFieldResizeGrip);
    if (field.right - field.left < size || field.bottom - field.top < size) return {};
    return {field.right - size, field.bottom - size, field.right, field.bottom};
}

void paint_toolbar_field_resize_grip(HDC dc, RECT grip, const Context& ui) noexcept {
    if (IsRectEmpty(&grip)) return;
    InflateRect(&grip, -ui.px(2), -ui.px(2));
    const POINT points[]{{grip.right, grip.top}, {grip.right, grip.bottom}, {grip.left, grip.bottom}};
    const auto oldBrush = SelectObject(dc, GetStockObject(DC_BRUSH));
    const auto oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
    const auto oldColor = SetDCBrushColor(dc, ui.colors().positive);
    Polygon(dc, points, ARRAYSIZE(points));
    SetDCBrushColor(dc, oldColor);
    SelectObject(dc, oldPen);
    SelectObject(dc, oldBrush);
}

bool HorizontalDrag::begin(HWND owner, int x) noexcept {
    if (!owner || owner_) return false;
    SetCapture(owner);
    if (GetCapture() != owner) return false;
    owner_ = owner;
    x_ = x;
    return true;
}

bool detail::BarSlide::enabled() noexcept { return client_motion_enabled(); }

UINT detail::BarSlide::message() noexcept { return frame_message(); }

bool detail::BarSlide::start(HWND target, RECT origin, RECT destination) noexcept {
    current = from = origin;
    to = destination;
    started = motion_clock();
    frameToken = frame_token();
    if (request_frame(target,message(),frameToken)) return true;
    frameToken = 0;
    current = to;
    return false;
}

bool detail::BarSlide::advance(HWND target, LPARAM available) noexcept {
    const auto elapsed = elapsed_ms(started);
    if (!available || elapsed >= barDuration || !IsWindowVisible(target) ||
        !request_frame(target,message(),frameToken)) {
        frameToken = 0;
        current = to;
        return false;
    }
    current = interpolate_rect(from,to,smooth_step(double(elapsed)/barDuration));
    return true;
}

bool PaneFrameRequest::request(HWND owner, UINT message, int x) noexcept {
    x_ = x;
    if (token_) return true;
    const auto token = frame_token();
    if (!request_frame(owner,message,token)) return false;
    token_ = token;
    return true;
}

std::optional<int> PaneFrameRequest::take(WPARAM token) noexcept {
    if (!token_ || token != token_) return std::nullopt;
    token_ = 0;
    return x_;
}
PaneLayoutPaint::PaneLayoutPaint(HWND pane) noexcept
    : owner_(pane ? GetParent(pane) : nullptr), previous_(paneLayoutOwner), pane_(pane), dc_(nullptr) {
    if (!owner_) return;
    dc_ = GetDC(pane_);
    paneLayoutOwner = owner_;
}

PaneLayoutPaint::~PaneLayoutPaint() {
    if (owner_) paneLayoutOwner = previous_;
    // Submit the draw commands before releasing the composited frame.
    if (dc_) {
        GdiFlush();
        ReleaseDC(pane_, dc_);
    }
}

void PaneLayoutPaint::repaint(const RECT& bounds) const noexcept {
    if (!owner_ || IsRectEmpty(&bounds)) return;
    // Position changes skipped repainting while controls were being moved. Repaint
    // the workspace, including the old pane boundaries.
    RedrawWindow(owner_, &bounds, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

void HorizontalDrag::end() noexcept {
    const auto owner = owner_;
    owner_ = nullptr;
    if (owner && GetCapture() == owner) ReleaseCapture();
}

namespace {
void paint_pane_divider(HDC dc, RECT area, const Context& ui, bool active, bool horizontal) noexcept {
    if (IsRectEmpty(&area)) return;
    const auto& colors = ui.colors();
    fill(dc, area, colors.canvas);
    const int width = std::max(1, ui.px(active ? 2 : 1));
    const LONG length = horizontal ? area.right : area.bottom;
    const LONG offset = ((horizontal ? area.bottom : area.right)-width)/2;
    const auto stripe = [&](LONG begin,LONG end,COLORREF color) {
        fill(dc,horizontal ? RECT{begin,offset,end,offset+width} : RECT{offset,begin,offset+width,end},color);
    };
    stripe(0,length,active ? colors.focus : colors.line);
    const LONG span = std::min<LONG>(length,ui.px(12));
    if (!active) stripe((length-span)/2,(length-span)/2+span,colors.muted);
}

struct DividerConfig {
    const Context& ui;
    bool horizontal;
};

struct DividerState : DividerConfig {
    PaneFrameRequest frame{};
    int origin{}, last{};
    bool dragging{}, hot{};
};

LRESULT CALLBACK pane_divider_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) noexcept {
    if (message == WM_NCCREATE) {
        const auto* config = static_cast<DividerConfig*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        auto* state = new(std::nothrow) DividerState{*config};
        if (!state) return FALSE;
        SetWindowLongPtrW(window,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(state));
        return TRUE;
    }
    auto* state = reinterpret_cast<DividerState*>(GetWindowLongPtrW(window,GWLP_USERDATA));
    if (!state) return DefWindowProcW(window,message,wp,lp);
    auto& s = *state;
    const auto notify = [&](PaneDrag phase,int delta) {
        PaneResize event{{window,0,pane_resize},phase,delta};
        SendMessageW(GetParent(window),WM_NOTIFY,0,reinterpret_cast<LPARAM>(&event));
    };
    const auto offset = [&] {
        POINT point{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        // The parent itself can move when resizing a bottom-docked pane.
        ClientToScreen(window,&point);
        return int(s.horizontal ? point.y : point.x);
    };
    const auto move = [&](int position) {
        const int delta = s.ui.dip(position-s.origin);
        if (s.last == delta) return;
        s.last = delta;
        notify(PaneDrag::move,delta);
    };
    if (message >= 0xc000 && message == frame_message()) {
        if (const auto x = s.frame.take(wp)) move(*x);
        return 0;
    }
    switch (message) {
    case WM_SETCURSOR:
        SetCursor(LoadCursorW(nullptr,s.horizontal ? IDC_SIZENS : IDC_SIZEWE));
        return TRUE;
    case WM_LBUTTONDOWN:
        if (!s.dragging) {
            SetCapture(window);
            if (GetCapture() != window) return 0;
            s.dragging = true;
            s.origin = offset();
            s.last = 0;
            InvalidateRect(window,nullptr,FALSE);
            notify(PaneDrag::begin,0);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (s.dragging) {
            const int x = offset();
            if (!s.frame.request(window,frame_message(),x)) move(x);
        } else if (!s.hot) {
            TRACKMOUSEEVENT leave{sizeof(leave),TME_LEAVE,window,0};
            s.hot = TrackMouseEvent(&leave) != FALSE;
            InvalidateRect(window,nullptr,FALSE);
        }
        return 0;
    case WM_MOUSELEAVE:
        s.hot = false;
        InvalidateRect(window,nullptr,FALSE);
        return 0;
    case WM_DPICHANGED_BEFOREPARENT:
    case WM_LBUTTONUP: case WM_CAPTURECHANGED: case WM_CANCELMODE:
        if (s.dragging) {
            s.frame.cancel();
            const bool commit = message == WM_LBUTTONUP;
            const int delta = commit ? s.ui.dip(offset()-s.origin) : 0;
            s.dragging = false;
            if (GetCapture() == window) ReleaseCapture();
            InvalidateRect(window,nullptr,FALSE);
            notify(commit ? PaneDrag::commit : PaneDrag::cancel,delta);
        }
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: case WM_PRINTCLIENT: {
        PAINTSTRUCT paint{};
        const auto dc = message == WM_PAINT ? BeginPaint(window, &paint) : reinterpret_cast<HDC>(wp);
        RECT area{};
        GetClientRect(window, &area);
        if (dc) paint_pane_divider(dc,area,s.ui,s.dragging || s.hot,s.horizontal);
        if (message == WM_PAINT) EndPaint(window, &paint);
        return 0;
    }
    case WM_NCDESTROY:
        SetWindowLongPtrW(window,GWLP_USERDATA,0);
        delete state;
        break;
    }
    return DefWindowProcW(window,message,wp,lp);
}
}

HWND create_pane_divider(HWND parent, const Context& ui, DividerDirection direction) noexcept {
    DividerConfig config{ui,direction == DividerDirection::horizontal};
    static constexpr wchar_t name[] = L"FW3.UI.PaneDivider";
    const auto instance = GetModuleHandleW(nullptr);
    static const bool registered = [instance] {
        WNDCLASSW cls{};
        cls.lpfnWndProc = pane_divider_proc;
        cls.hInstance = instance;
        cls.lpszClassName = name;
        return RegisterClassW(&cls) != 0;
    }();
    return registered ? CreateWindowExW(0,name,L"",WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS,
                                       0,0,0,0,parent,nullptr,instance,&config) : nullptr;
}

HIMAGELIST make_tool_images(HWND owner, const Context& ui, std::span<const ToolIcon> icons, int height,
                            bool selectedImages) noexcept {
    if (icons.empty()) return nullptr;
    const auto iconSize = ui.px(metrics::commandIcon);
    const auto width = iconSize + ui.px(space::xs);
    const auto pixels = std::max(iconSize, ui.px(height));
    const auto count = icons.size() * (selectedImages ? 2 : 1);
    const auto images = ImageList_Create(width, pixels, ILC_COLOR32, static_cast<int>(count), 0);
    if (!images) return nullptr;
    ImageList_SetBkColor(images, CLR_NONE);
    const auto screen = GetDC(owner);
    const auto dc = screen ? CreateCompatibleDC(screen) : nullptr;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -pixels;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void* bits{};
    const auto bitmap = dc ? CreateDIBSection(screen, &info, DIB_RGB_COLORS, &bits, nullptr, 0) : nullptr;
    if (screen) ReleaseDC(owner, screen);
    bool ok = bitmap != nullptr;
    if (bitmap) {
        for (size_t i = 0; i < count; ++i) {
            const auto icon = icons[i % icons.size()];
            const auto color = i >= icons.size() ? ui.colors().onAccent : ui.colors().text;
            const auto old = SelectObject(dc, bitmap);
            fill(dc, {0,0,width,pixels}, RGB(0,0,0));
            draw_tool_icon(dc, ui, icon, {(width-iconSize)/2,(pixels-iconSize)/2}, RGB(255,255,255));
            GdiFlush();
            SelectObject(dc, old);
            // ImageList_Add premultiplies 32-bit input. Keep the edge color at full intensity here.
            const DWORD rgb = (GetRValue(color) << 16) | (GetGValue(color) << 8) | GetBValue(color);
            for (auto& pixel : std::span(static_cast<DWORD*>(bits), static_cast<size_t>(width) * pixels)) {
                const DWORD alpha = pixel & 0xff;
                pixel = alpha ? (alpha << 24) | rgb : 0;
            }
            if (ImageList_Add(images, bitmap, nullptr) < 0) { ok = false; break; }
        }
        DeleteObject(bitmap);
    }
    if (dc) DeleteDC(dc);
    if (ok) return images;
    ImageList_Destroy(images);
    return nullptr;
}

HBRUSH toolbar_edit_colors(const Context& ui,HDC dc,HWND edit) noexcept {
    const auto& c=ui.colors();
    const bool enabled=IsWindowEnabled(edit)!=FALSE;
    const bool focused=enabled&&GetFocus()==edit;
    const auto background=toolbar_field_background(ui,focused);
    SetTextColor(dc,toolbar_field_text(ui,enabled,focused,c.text));
    SetBkColor(dc,background);
    SetDCBrushColor(dc,background);
    return static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
}

bool style_scrollbars(const Context& ui, HWND control) noexcept {
    return attach_scrollbars(ui, control, false);
}

int scroll_track_position(HWND target,int bar,const SCROLLINFO& info) noexcept {
    return scrollCommand.target==target && scrollCommand.bar==bar ? scrollCommand.position : info.nTrackPos;
}

namespace {
LRESULT CALLBACK vertical_scrollbar_proc(HWND window,UINT msg,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) noexcept {
    auto& view=*reinterpret_cast<ScrollbarView*>(ref);
    if (msg==WM_NCDESTROY) {
        RemoveWindowSubclass(window,vertical_scrollbar_proc,id);
        delete &view;
        return DefSubclassProc(window,msg,wp,lp);
    }
    if (view.ui->high_contrast()) return DefSubclassProc(window,msg,wp,lp);
    if (msg==WM_ERASEBKGND) return 1;
    if (msg==WM_PRINTCLIENT) { render_scrollbar(view,reinterpret_cast<HDC>(wp)); return 0; }
    if (scrollbar_input(window,view,msg,wp,lp)) return 0;
    if (msg==WM_PAINT) {
        ValidateRect(window,nullptr);
        RECT client{};
        GetClientRect(window,&client);
        refresh_scrollbar(view,client);
        return 0;
    }
    const auto result=DefSubclassProc(window,msg,wp,lp);
    if (msg==SBM_SETSCROLLINFO || msg==SBM_SETPOS || msg==WM_SIZE || msg==WM_SHOWWINDOW) {
        RECT client{};
        GetClientRect(window,&client);
        refresh_scrollbar(view,client);
    }
    return result;
}
}

bool style_vertical_scrollbar(const Context& ui, HWND control) noexcept {
    if (!control) return false;
    DWORD_PTR ref{};
    if (!GetWindowSubclass(control,vertical_scrollbar_proc,subclassId,&ref)) {
        auto* view=new(std::nothrow) ScrollbarView{true,control,control,&ui};
        if (!view) return false;
        view->standalone=true;
        ref=reinterpret_cast<DWORD_PTR>(view);
        if (!SetWindowSubclass(control,vertical_scrollbar_proc,subclassId,ref)) { delete view; return false; }
    }
    auto& view=*reinterpret_cast<ScrollbarView*>(ref);
    view.ui=&ui;
    view.bounds={};
    const auto style=GetWindowLongPtrW(control,GWL_EXSTYLE);
    SetWindowLongPtrW(control,GWL_EXSTYLE,ui.high_contrast()?style&~LONG_PTR(WS_EX_LAYERED):style|WS_EX_LAYERED);
    InvalidateRect(control,nullptr,FALSE);
    return true;
}


LRESULT CALLBACK DialogAppearance::procedure(HWND hwnd, UINT message, WPARAM wp, LPARAM lp,
                                                UINT_PTR id, DWORD_PTR ref) noexcept {
    auto& dialog = *reinterpret_cast<DialogAppearance*>(ref);
    switch (message) {
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, procedure, id);
        break;
    case WM_DPICHANGED: {
        const auto result=DefSubclassProc(hwnd,message,wp,lp);
        dialog.apply(hwnd,LOWORD(wp));
        return result;
    }
    case WM_NOTIFY: {
        const auto* notice=reinterpret_cast<const NMHDR*>(lp);
        if(notice && notice->code==NM_CUSTOMDRAW && !dialog.core.high_contrast()) {
            const auto& draw = *reinterpret_cast<const NMCUSTOMDRAW*>(notice);
            DWORD_PTR reference{};
            if ((draw.dwDrawStage == CDDS_PREERASE || draw.dwDrawStage == CDDS_PREPAINT) &&
                GetWindowSubclass(notice->hwndFrom,dialog_control_proc,3,&reference)) {
                InvalidateRect(notice->hwndFrom,nullptr,FALSE);
                return CDRF_SKIPDEFAULT;
            }
            wchar_t name[32]{};
            GetClassNameW(notice->hwndFrom,name,int(std::size(name)));
            if(CompareStringOrdinal(name,-1,TRACKBAR_CLASSW,-1,TRUE)==CSTR_EQUAL)
                return paint_dialog_slider(dialog.core,*reinterpret_cast<const NMCUSTOMDRAW*>(notice));
        }
        break;
    }
    case WM_CTLCOLORDLG: case WM_CTLCOLORBTN: case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT: case WM_CTLCOLORLISTBOX: {
        const auto dc = reinterpret_cast<HDC>(wp);
        const auto child = reinterpret_cast<HWND>(lp);
        const auto& c = dialog.core.colors();
        const bool error = dialog.errorControl_ && GetDlgCtrlID(child) == dialog.errorControl_;
        SetTextColor(dc, error ? c.error : IsWindowEnabled(child) ? c.text : c.disabledText);
        SetBkColor(dc, c.surface);
        return reinterpret_cast<LRESULT>(dialog.core.surface_brush());
    }
    case WM_COMMAND:
        if (HIWORD(wp) == CBN_SELCHANGE || HIWORD(wp) == CBN_DROPDOWN || HIWORD(wp) == CBN_CLOSEUP) {
            const auto combo = reinterpret_cast<HWND>(lp);
            DWORD_PTR data{};
            if (combo && GetWindowSubclass(combo, dialog_control_proc, 2, &data)) InvalidateRect(combo, nullptr, FALSE);
        }
        break;
    }
    return DefSubclassProc(hwnd, message, wp, lp);
}

void DialogAppearance::apply(HWND hwnd, UINT dpi) noexcept {
    if (!core.update_resources(dpi, theme)) return;
    SetWindowSubclass(hwnd, procedure, subclassId, reinterpret_cast<DWORD_PTR>(this));
    core.apply_window_theme(hwnd);
    EnumChildWindows(hwnd, theme_dialog_child, reinterpret_cast<LPARAM>(&core));
    core.release_previous_fonts();
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
}

namespace {
void paint_content_frame(HWND control, HDC dc, const Context& ui) noexcept {
    RECT bounds{};
    GetWindowRect(control, &bounds);
    OffsetRect(&bounds, -bounds.left, -bounds.top);
    frame(dc, bounds, ui.colors().border, ui.px(1));
}

LRESULT CALLBACK content_frame_proc(HWND control, UINT message, WPARAM wp, LPARAM lp,
                                    UINT_PTR id, DWORD_PTR reference) noexcept {
    const auto& ui = *reinterpret_cast<const Context*>(reference);
    if (message == WM_NCCALCSIZE) {
        auto& bounds = wp ? reinterpret_cast<NCCALCSIZE_PARAMS*>(lp)->rgrc[0] : *reinterpret_cast<RECT*>(lp);
        const int edge = ui.px(1);
        if (bounds.right - bounds.left > 2 * edge && bounds.bottom - bounds.top > 2 * edge)
            InflateRect(&bounds, -edge, -edge);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(control, content_frame_proc, id);
    }
    const auto result = DefSubclassProc(control, message, wp, lp);
    if (message == WM_NCPAINT) {
        if (const HDC dc = GetWindowDC(control)) {
            paint_content_frame(control, dc, ui);
            ReleaseDC(control, dc);
        }
    } else if (message == WM_PRINT && (lp & PRF_NONCLIENT) &&
               (!(lp & PRF_CHECKVISIBLE) || IsWindowVisible(control))) {
        paint_content_frame(control, reinterpret_cast<HDC>(wp), ui);
    }
    return result;
}
}

bool style_content_frame(HWND control, const Context& ui) noexcept {
    if (!SetWindowSubclass(control, content_frame_proc, 1, reinterpret_cast<DWORD_PTR>(&ui))) return false;
    clear_native_control_edge(control);
    return SetWindowPos(control, nullptr, 0, 0, 0, 0,
                        SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED) != FALSE;
}

bool style_list(const Context& ui, HWND control) noexcept {
    if (has_native_control_edge(control) || GetWindowSubclass(control, content_frame_proc, 1, nullptr))
        (void)style_content_frame(control, ui);
    const HWND header = ListView_GetHeader(control);
    if (header && !SetWindowSubclass(header, header_proc, subclassId, reinterpret_cast<DWORD_PTR>(&ui)))
        return false;
    ui.set_font(control);
    const auto& c = ui.colors();
    ListView_SetBkColor(control, c.surface);
    ListView_SetTextBkColor(control, c.surface);
    ListView_SetTextColor(control, c.text);
    if (header) {
        ui.set_font(header, Type::strong);
        InvalidateRect(header, nullptr, TRUE);
    }
    if (!attach_scrollbars(ui, control, true)) return false;
    const auto parent = GetParent(control);
    return parent && SetWindowSubclass(parent, report_selection_proc, subclassId, 0);
}

void set_report_alert_column(HWND control,int column) noexcept {
    DWORD_PTR ref{};
    if(!GetWindowSubclass(control,list_proc,subclassId,&ref)) return;
    auto& style=*reinterpret_cast<ListStyle*>(ref);
    if(style.alertColumn==column) return;
    style.alertColumn=column;
    InvalidateRect(control,nullptr,FALSE);
}

bool report_column_resize(const Context& ui, HWND list, const NMHDR& notice,
                          int* widths, size_t count) noexcept {
    if (notice.code != HDN_ENDTRACKW || notice.hwndFrom != ListView_GetHeader(list)) return false;
    const auto& column = reinterpret_cast<const NMHEADERW&>(notice);
    if (column.iItem < 0 || static_cast<size_t>(column.iItem) >= count ||
        !column.pitem || !(column.pitem->mask & HDI_WIDTH)) return false;
    auto& width = widths[column.iItem];
    const auto resized = std::clamp(ui.dip(column.pitem->cxy), 24, 10000);
    if (resized == width) return false;
    width = resized;
    return true;
}

void insert_report_group(HWND list, int id, const wchar_t* title, bool collapsed) noexcept {
    LVGROUP group{};
    group.cbSize = sizeof group;
    group.mask = LVGF_GROUPID | LVGF_HEADER | LVGF_STATE;
    group.iGroupId = id;
    group.pszHeader = const_cast<LPWSTR>(title);
    group.stateMask = LVGS_COLLAPSIBLE | LVGS_COLLAPSED;
    group.state = LVGS_COLLAPSIBLE | (collapsed ? LVGS_COLLAPSED : 0);
    DWORD_PTR data = 0;
    if (GetWindowSubclass(list, list_proc, subclassId, &data)) {
        reinterpret_cast<ListStyle*>(data)->sizeGroupHeaders = true;
        group.mask |= LVGF_TITLEIMAGE;
        group.iTitleImage = 0;
    }
    ListView_InsertGroup(list, -1, &group);
}

LRESULT draw_report_groups(const Context& ui, const NMLVCUSTOMDRAW& draw) noexcept {
    if (ui.high_contrast()) return CDRF_DODEFAULT;
    const auto& item = draw.nmcd;
    if (item.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYPOSTPAINT;
    if (item.dwDrawStage != CDDS_POSTPAINT) return CDRF_DODEFAULT;

    const HWND list = item.hdr.hwndFrom;
    const auto viewport = report_group_viewport(list);
    const auto saved = SaveDC(item.hdc);
    if (!saved) return CDRF_DODEFAULT;
    IntersectClipRect(item.hdc, viewport.left, viewport.top, viewport.right, viewport.bottom);
    const auto& colors = ui.colors();
    const int count = static_cast<int>(ListView_GetGroupCount(list));
    for (int index = 0; index < count; ++index) {
        wchar_t title[256]{};
        LVGROUP group{};
        group.cbSize = sizeof group;
        group.mask = LVGF_GROUPID | LVGF_HEADER | LVGF_STATE;
        group.stateMask = LVGS_COLLAPSIBLE | LVGS_COLLAPSED | LVGS_FOCUSED;
        group.pszHeader = title;
        group.cchHeader = static_cast<int>(std::size(title));
        RECT area{};
        if (!ListView_GetGroupInfoByIndex(list, index, &group) ||
            !report_group_header(list, group.iGroupId, viewport, area) || !RectVisible(item.hdc, &area)) continue;
        fill(item.hdc, area, colors.hover);
        fill(item.hdc, {area.left, area.bottom - ui.px(1), area.right, area.bottom}, colors.line);
        if ((group.state & LVGS_FOCUSED) && GetFocus() == list && !(SendMessageW(list, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
            frame(item.hdc, area, colors.focus, ui.px(1));
        area.left += ui.px(space::sm);
        if (group.state & LVGS_COLLAPSIBLE) {
            const LONG x = area.left + ui.px(space::xs);
            const LONG y = (area.top + area.bottom) / 2;
            const LONG a = ui.px(space::xs);
            const LONG b = ui.px(2);
            const bool collapsed = (group.state & LVGS_COLLAPSED) != 0;
            const POINT arrow[]{{x - a, y - (collapsed ? a : b)},
                                {x + (collapsed ? b : 0), y + (collapsed ? 0 : b)},
                                {x + (collapsed ? -a : a), y + (collapsed ? a : -b)}};
            const auto pen = CreatePen(PS_SOLID, std::max(1, ui.px(1)), colors.text);
            if (pen) {
                const auto old = SelectObject(item.hdc, pen);
                Polyline(item.hdc, arrow, static_cast<int>(std::size(arrow)));
                SelectObject(item.hdc, old);
                DeleteObject(pen);
            }
            area.left += ui.px(space::lg);
        }
        area.right -= ui.px(space::sm);
        ui.text(item.hdc, area, title, Type::strong, colors.text);
    }
    RestoreDC(item.hdc, saved);
    return CDRF_DODEFAULT;
}

bool ReportSort::click(HWND list, const NMHDR& notification) noexcept {
    if (notification.hwndFrom != list || notification.code != LVN_COLUMNCLICK) return false;
    const int next = reinterpret_cast<const NMLISTVIEW&>(notification).iSubItem;
    const auto header = ListView_GetHeader(list);
    if (next < 0 || next >= Header_GetItemCount(header)) return false;
    ascending = next != column || !ascending;
    column = next;
    show(list);
    return true;
}

LRESULT emphasize_report_row(const Context& ui, NMLVCUSTOMDRAW& draw) noexcept {
    const auto stage = draw.nmcd.dwDrawStage;
    if (stage == CDDS_ITEMPREPAINT) return CDRF_NOTIFYSUBITEMDRAW;
    if (stage != (CDDS_ITEMPREPAINT | CDDS_SUBITEM) ||
        (ListView_GetItemState(draw.nmcd.hdr.hwndFrom, static_cast<int>(draw.nmcd.dwItemSpec), LVIS_SELECTED) & LVIS_SELECTED))
        return CDRF_DODEFAULT;
    const auto& c = ui.colors();
    const auto tint = [](unsigned surface, unsigned accent) { return (surface * 3 + accent) / 4; };
    draw.clrTextBk = ui.high_contrast() ? GetSysColor(COLOR_INFOBK) :
        RGB(tint(GetRValue(c.surface), GetRValue(c.error)), tint(GetGValue(c.surface), GetGValue(c.error)),
            tint(GetBValue(c.surface), GetBValue(c.error)));
    draw.clrText = ui.high_contrast() ? GetSysColor(COLOR_INFOTEXT) : c.text;
    return CDRF_DODEFAULT;
}

void ReportSort::show(HWND list) const noexcept {
    const auto header = ListView_GetHeader(list);
    const int count = Header_GetItemCount(header);
    for (int index = 0; index < count; ++index) {
        HDITEMW item{};
        item.mask = HDI_FORMAT;
        if (!Header_GetItem(header, index, &item)) continue;
        const int marker = index == column ? (ascending ? HDF_SORTUP : HDF_SORTDOWN) : 0;
        const int format = (item.fmt & ~(HDF_SORTUP | HDF_SORTDOWN)) | marker;
        if (item.fmt == format) continue;
        item.fmt = format;
        Header_SetItem(header, index, &item);
    }
}

void set_tool_button_enabled(HWND control, bool enabled) noexcept {
    if ((IsWindowEnabled(control) != FALSE) != enabled) EnableWindow(control, enabled);
}

namespace {
constexpr UINT_PTR compactTreeId = 83;

int tree_shift(HWND tree, HTREEITEM item, int indentPercent) noexcept {
    int depth = 0;
    for (; item && (item = TreeView_GetParent(tree,item)); ++depth) {}
    return MulDiv(depth * TreeView_GetIndent(tree),100 - indentPercent,100);
}

int tree_shift_at(HWND tree, int y, int percent) noexcept {
    TVHITTESTINFO row{{0,y}};
    return tree_shift(tree,TreeView_HitTest(tree,&row),percent);
}

int compact_tree_x(HWND tree,int x,int y,int percent) noexcept {
    RECT client{};
    GetClientRect(tree,&client);
    if (x < client.left || x >= client.right) return x;
    return std::min<int>(client.right - 1,x + tree_shift_at(tree,y,percent));
}

LRESULT CALLBACK compact_tree_proc(HWND tree,UINT message,WPARAM wp,LPARAM lp,UINT_PTR id,DWORD_PTR ref) noexcept {
    const auto percent = static_cast<int>(ref);
    switch (message) {
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        TVHITTESTINFO hit{{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)}};
        const auto node = hit_test_tree(tree,hit);
        SetFocus(tree);
        if (!node) return 0;
        if (hit.flags & TVHT_ONITEMBUTTON) {
            if (message == WM_LBUTTONDOWN) TreeView_Expand(tree,node,TVE_TOGGLE);
        } else if (message == WM_LBUTTONDOWN) TreeView_SelectItem(tree,node);
        else {
            NMHDR click{tree,static_cast<UINT_PTR>(GetDlgCtrlID(tree)),NM_DBLCLK};
            if (!SendMessageW(GetParent(tree),WM_NOTIFY,click.idFrom,reinterpret_cast<LPARAM>(&click)))
                TreeView_Expand(tree,node,TVE_TOGGLE);
        }
        return 0;
    }
    case WM_LBUTTONUP: return 0;
    case WM_RBUTTONDOWN: case WM_RBUTTONDBLCLK: SetFocus(tree); return 0;
    case WM_RBUTTONUP: {
        POINT screen{GET_X_LPARAM(lp),GET_Y_LPARAM(lp)};
        ClientToScreen(tree,&screen);
        return SendMessageW(GetParent(tree),WM_CONTEXTMENU,reinterpret_cast<WPARAM>(tree),MAKELPARAM(screen.x,screen.y));
    }
    case WM_MOUSEMOVE:
        lp = MAKELPARAM(compact_tree_x(tree,GET_X_LPARAM(lp),GET_Y_LPARAM(lp),percent),GET_Y_LPARAM(lp));
        break;
    case TVM_EDITLABELW: {
        const auto edit = reinterpret_cast<HWND>(DefSubclassProc(tree,message,wp,lp));
        RECT bounds{};
        if (edit && GetWindowRect(edit,&bounds)) {
            MapWindowPoints(nullptr,tree,reinterpret_cast<POINT*>(&bounds),2);
            SetWindowPos(edit,nullptr,bounds.left-tree_shift(tree,reinterpret_cast<HTREEITEM>(lp),percent),
                bounds.top,0,0,SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return reinterpret_cast<LRESULT>(edit);
    }
    case WM_NCDESTROY: RemoveWindowSubclass(tree,compact_tree_proc,id); break;
    }
    return DefSubclassProc(tree,message,wp,lp);
}

LRESULT draw_compact_tree(const Context& ui, NMTVCUSTOMDRAW& draw,int percent,TreeRowStyle style,
                          const wchar_t* title,const wchar_t* trailing,TreeInsertMark insert,ToolIcon trailingWarning) noexcept {
    const auto& item = draw.nmcd;
    if (item.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (item.dwDrawStage != CDDS_ITEMPREPAINT) return CDRF_DODEFAULT;
    const auto tree = item.hdr.hwndFrom;
    const auto node = reinterpret_cast<HTREEITEM>(item.dwItemSpec);
    RECT label{}, area{};
    GetClientRect(tree,&area);
    if (!TreeView_GetItemRect(tree,node,&label,TRUE)) return CDRF_DODEFAULT;
    area.top = label.top;
    area.bottom = label.bottom;
    label.left -= tree_shift(tree,node,percent);
    label.right = area.right - ui.px(space::xs);
    const auto editing = TreeView_GetEditControl(tree);
    const bool selected = node == TreeView_GetSelection(tree);
    const bool dropTarget = node == TreeView_GetDropHilight(tree);
    const auto focus = GetFocus();
    const bool focused = focus == tree || (editing && focus == editing);
    const auto& colors = ui.colors();
    const bool heading = style == TreeRowStyle::heading;
    const bool accent = heading || dropTarget || (selected && focused && ui.high_contrast());
    const auto foreground = accent ? colors.onAccent : colors.text;
    if (style == TreeRowStyle::dividerAbove) {
        const auto rowTop = std::max(area.top,area.bottom - TreeView_GetItemHeight(tree));
        fill(item.hdc,{area.left,area.top,area.right,rowTop},colors.surface);
        const auto divider = area.top + (rowTop - area.top) / 2;
        fill(item.hdc,{area.left+ui.px(space::xs),divider,area.right-ui.px(space::xs),divider+ui.px(1)},colors.line);
        label.top = area.top = rowTop;
    }
    const auto background = accent ? colors.accent : selected ? (focused ? colors.pressed : colors.hover) : colors.surface;
    if (selected && !accent && !ui.high_contrast()) {
        fill(item.hdc,area,colors.surface);
        paint_rounded_frame(item.hdc,area,background,background,ui.px(metrics::controlCorner),ui.px(1));
    } else fill(item.hdc,area,background);
    wchar_t caption[4097]{};
    TVITEMW info{};
    info.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_CHILDREN | TVIF_STATE;
    info.hItem = node;
    info.pszText = caption;
    info.cchTextMax = static_cast<int>(std::size(caption));
    info.stateMask = TVIS_EXPANDED;
    if (!TreeView_GetItem(tree,&info)) return CDRF_DODEFAULT;
    const auto images = TreeView_GetImageList(tree,TVSIL_NORMAL);
    int w{}, h{};
    if (images) ImageList_GetIconSize(images,&w,&h);
    const auto glyphLeft = label.left - (w ? w + ui.px(2) : 0);
    const auto centerY = (area.top + area.bottom) / 2;
    if (images) {
        const auto image = accent ? info.iSelectedImage : info.iImage;
        if (image >= 0) ImageList_Draw(images,image,item.hdc,glyphLeft,centerY-h/2,ILD_TRANSPARENT);
    }
    if (info.cChildren) {
        const auto centerX = glyphLeft - static_cast<int>(TreeView_GetIndent(tree)) / 2;
        const auto radius = ui.px(4);
        const auto stroke = ui.px(1);
        frame(item.hdc,{centerX-radius,centerY-radius,centerX+radius+stroke,centerY+radius+stroke},foreground,stroke);
        const auto arm = ui.px(2);
        fill(item.hdc,{centerX-arm,centerY,centerX+arm+stroke,centerY+stroke},foreground);
        if (!(info.state & TVIS_EXPANDED))
            fill(item.hdc,{centerX,centerY-arm,centerX+stroke,centerY+arm+stroke},foreground);
    }
    if (!editing || !selected) {
        constexpr UINT textFlags = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
        if (trailingWarning != ToolIcon::none) {
            const auto size = ui.px(metrics::commandIcon);
            const auto left = label.right - size;
            draw_tool_icon(item.hdc,ui,trailingWarning,{left,centerY-size/2},
                accent || ui.high_contrast() ? foreground : colors.error);
            label.right = left - ui.px(space::xs);
        }
        if (trailing && *trailing) {
            SIZE extent{};
            const auto font = SelectObject(item.hdc,ui.font(Type::smallCaption));
            GetTextExtentPoint32W(item.hdc,trailing,lstrlenW(trailing),&extent);
            SelectObject(item.hdc,font);
            const auto left = label.right - extent.cx;
            if (left - label.left >= ui.px(space::md * 2)) {
                ui.text(item.hdc,{left,label.top,label.right,label.bottom},trailing,Type::smallCaption,
                        accent ? foreground : colors.muted,textFlags | DT_RIGHT);
                label.right = left - ui.px(space::xs);
            } else title = nullptr;
        }
        ui.text(item.hdc,label,title ? title : caption,heading ? Type::strong : Type::body,foreground,textFlags | DT_LEFT);
    }
    if (heading && selected && focused) {
        auto focusBounds = area;
        const auto stroke = ui.px(1);
        InflateRect(&focusBounds,-stroke,-stroke);
        frame(item.hdc,focusBounds,foreground,stroke);
    }
    if (insert != TreeInsertMark::none) {
        const auto thickness = ui.px(2);
        const auto y = insert == TreeInsertMark::before ? area.top : area.bottom - thickness;
        const auto left = std::max(area.left,glyphLeft - ui.px(3));
        fill(item.hdc,{left,y,area.right-ui.px(space::xs),y+thickness},accent ? foreground : colors.accent);
    }
    return CDRF_SKIPDEFAULT;
}
}

HTREEITEM hit_test_tree(HWND control, TVHITTESTINFO& hit) noexcept {
    DWORD_PTR percent{};
    if (!GetWindowSubclass(control,compact_tree_proc,compactTreeId,&percent))
        return TreeView_HitTest(control,&hit);
    auto native = hit;
    native.pt.x = compact_tree_x(control,hit.pt.x,hit.pt.y,static_cast<int>(percent));
    const auto item = TreeView_HitTest(control,&native);
    hit.flags = native.flags;
    hit.hItem = native.hItem;
    return item;
}

bool tree_label_rect(HWND control, HTREEITEM item, RECT& bounds) noexcept {
    if (!TreeView_GetItemRect(control,item,&bounds,TRUE)) return false;
    DWORD_PTR percent{};
    if (GetWindowSubclass(control,compact_tree_proc,compactTreeId,&percent))
        OffsetRect(&bounds,-tree_shift(control,item,static_cast<int>(percent)),0);
    return true;
}

int tree_drop_preview_width(const Context& ui,HWND tree,const wchar_t* label,int image) noexcept {
    SIZE textSize{};
    if (const auto dc = GetDC(tree)) {
        const auto font = SelectObject(dc,ui.font(Type::strong));
        GetTextExtentPoint32W(dc,label,lstrlenW(label),&textSize);
        SelectObject(dc,font);
        ReleaseDC(tree,dc);
    }
    int width{}, height{};
    const auto images = TreeView_GetImageList(tree,TVSIL_NORMAL);
    if (images && image >= 0) ImageList_GetIconSize(images,&width,&height);
    return textSize.cx + width + ui.px(space::xs) * (width ? 3 : 2) + ui.px(2);
}

RECT tree_drop_preview_rect(const Context& ui,HWND tree,HTREEITEM target,TreeInsertMark insert,int width) noexcept {
    RECT row{}, client{};
    if (!target || !tree_label_rect(tree,target,row) || !GetClientRect(tree,&client) ||
        row.bottom <= client.top || row.top >= client.bottom) return {};
    const auto height = static_cast<LONG>(ui.px(metrics::treeRow));
    if (client.bottom < height || client.right < ui.px(48)) return {};
    const auto margin = static_cast<LONG>(ui.px(3));
    const auto badgeWidth = std::min(static_cast<LONG>(width),client.right - 2 * margin);
    DWORD_PTR indentPercent{};
    if (!GetWindowSubclass(tree,compact_tree_proc,compactTreeId,&indentPercent)) indentPercent = 100;
    const auto indent = MulDiv(static_cast<int>(TreeView_GetIndent(tree)),static_cast<int>(indentPercent),100);
    const auto childIndent = insert == TreeInsertMark::none ? indent : 0;
    const auto left = std::clamp(row.left + childIndent - ui.px(20),margin,client.right - margin - badgeWidth);
    const auto edge = insert == TreeInsertMark::before ? row.top : row.bottom;
    const auto top = std::clamp(insert == TreeInsertMark::none ? edge : edge - height / 2,
                               client.top,client.bottom - height);
    return {left,top,left+badgeWidth,top+height};
}

void draw_tree_drop_preview(const Context& ui,HDC dc,HWND tree,RECT area,const wchar_t* label,int image) noexcept {
    if (IsRectEmpty(&area) || !label || !*label) return;
    const auto images = TreeView_GetImageList(tree,TVSIL_NORMAL);
    int width{}, height{};
    if (images && image >= 0) ImageList_GetIconSize(images,&width,&height);
    const auto padding = ui.px(space::xs);
    const auto labelLeft = area.left + padding + (width ? width + padding : 0);
    const auto& colors = ui.colors();
    fill(dc,area,colors.accent);
    frame(dc,area,colors.onAccent,ui.px(1));
    if (width) ImageList_Draw(images,image,dc,area.left+padding,(area.top+area.bottom-height)/2,ILD_TRANSPARENT);
    ui.text(dc,{labelLeft,area.top,area.right-padding,area.bottom},label,Type::strong,colors.onAccent);
}

void style_tree(const Context& ui, HWND control, int rowHeightPercent, int indentPercent) noexcept {
    if (has_native_control_edge(control) || GetWindowSubclass(control, content_frame_proc, 1, nullptr))
        (void)style_content_frame(control, ui);
    ui.set_font(control);
    auto rowHeight = ui.px(metrics::treeRow);
    if (rowHeightPercent != 100) rowHeight = 2 * MulDiv(rowHeight / 2,rowHeightPercent,100);
    TreeView_SetItemHeight(control,rowHeight);
    if (GetWindowLongPtrW(GetParent(control), GWL_EXSTYLE) & WS_EX_COMPOSITED)
        TreeView_SetExtendedStyle(control, TVS_EX_DOUBLEBUFFER, TVS_EX_DOUBLEBUFFER);
    if (indentPercent != 100)
        SetWindowSubclass(control,compact_tree_proc,compactTreeId,static_cast<DWORD_PTR>(indentPercent));
    else RemoveWindowSubclass(control,compact_tree_proc,compactTreeId);
    TreeView_SetBkColor(control, ui.colors().surface);
    TreeView_SetTextColor(control, ui.colors().text);
    TreeView_SetLineColor(control, ui.colors().border);
    (void)attach_scrollbars(ui, control, false);
}

LRESULT draw_tree_selection(const Context& ui, NMTVCUSTOMDRAW& draw,TreeRowStyle style,
                            const wchar_t* title,const wchar_t* trailing,TreeInsertMark insert,ToolIcon trailingWarning) noexcept {
    DWORD_PTR percent{};
    if (GetWindowSubclass(draw.nmcd.hdr.hwndFrom,compact_tree_proc,compactTreeId,&percent))
        return draw_compact_tree(ui,draw,static_cast<int>(percent),style,title,trailing,insert,trailingWarning);
    if (ui.high_contrast() || ui.theme() != Theme::dark) return CDRF_DODEFAULT;
    auto& item = draw.nmcd;
    if (item.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
    if (item.dwDrawStage != CDDS_ITEMPREPAINT ||
        reinterpret_cast<HTREEITEM>(item.dwItemSpec) != TreeView_GetSelection(item.hdr.hwndFrom))
        return CDRF_DODEFAULT;
    item.uItemState &= ~CDIS_SELECTED;
    draw.clrText = ui.colors().text;
    draw.clrTextBk = GetFocus() == item.hdr.hwndFrom ? ui.colors().pressed : ui.colors().hover;
    return CDRF_DODEFAULT;
}

LRESULT draw_report_summary(const Context& ui, const NMLVCUSTOMDRAW& draw,
                            const wchar_t* title, const wchar_t* detail, int trailing) noexcept {
    const auto& row = draw.nmcd;
    RECT textArea{}, area{}, client{};
    if (!ListView_GetItemRect(row.hdr.hwndFrom, static_cast<int>(row.dwItemSpec), &textArea, LVIR_BOUNDS) ||
        !GetClientRect(row.hdr.hwndFrom, &client) || !IntersectRect(&area, &textArea, &client))
        return CDRF_DODEFAULT;
    const auto state = ListView_GetItemState(row.hdr.hwndFrom, static_cast<int>(row.dwItemSpec),
                                            LVIS_SELECTED | LVIS_FOCUSED);
    const bool selected = (state & LVIS_SELECTED) != 0;
    const auto& c = ui.colors();
    const bool contrastSelection = selected && ui.high_contrast();
    fill(row.hdc, area, contrastSelection ? c.accent : selected ? c.pressed : c.surface);
    if ((state & LVIS_FOCUSED) && GetFocus() == row.hdr.hwndFrom)
        frame(row.hdc, area, c.focus, ui.px(1));
    const LONG left = area.left + ui.px(space::sm);
    const LONG right = area.right - ui.px(space::sm + trailing);
    ui.text(row.hdc, {left, textArea.top + ui.px(3), right, textArea.top + ui.px(22)},
            title, Type::body, contrastSelection ? c.onAccent : c.text);
    ui.text(row.hdc, {left, textArea.top + ui.px(21), right, textArea.top + ui.px(38)},
            detail, Type::caption, contrastSelection ? c.onAccent : c.muted);
    return CDRF_SKIPDEFAULT;
}

void style_progress(const Context& ui, HWND control) noexcept {
    SetWindowTheme(control, L"", L"");
    SendMessageW(control, PBM_SETBKCOLOR, 0, ui.colors().line);
    SendMessageW(control, PBM_SETBARCOLOR, 0, ui.colors().accent);
    InvalidateRect(control, nullptr, TRUE);
}

namespace {
constexpr UINT_PTR compactProgressId = 84;

void paint_compact_progress(HWND control, HDC dc, const Context& ui) noexcept {
    RECT area{};
    GetClientRect(control, &area);
    const auto& colors = ui.colors();
    const int radius = ui.high_contrast() ? 0 : ui.px(metrics::controlCorner);
    fill(dc,area,colors.surface);
    fill_rounded(dc,area,ui.high_contrast() ? colors.disabledText : colors.line,radius);

    PBRANGE range{};
    SendMessageW(control, PBM_GETRANGE, 0, reinterpret_cast<LPARAM>(&range));
    if (range.iHigh <= range.iLow) return;
    const auto position = SendMessageW(control, PBM_GETPOS, 0, 0);
    const double fraction = static_cast<double>(position - range.iLow) /
                            (static_cast<double>(range.iHigh) - range.iLow);
    area.right = area.left + static_cast<LONG>((area.right - area.left) * std::clamp(fraction,0.0,1.0));
    const auto state = SendMessageW(control,PBM_GETSTATE,0,0);
    const auto color = ui.high_contrast() ? colors.accent
        : state == PBST_ERROR ? colors.error : state == PBST_PAUSED ? colors.muted : colors.accent;
    fill_rounded(dc,area,color,radius);
}

LRESULT CALLBACK compact_progress_proc(HWND control, UINT message, WPARAM wp, LPARAM lp,
                                        UINT_PTR id, DWORD_PTR reference) {
    const auto& ui = *reinterpret_cast<const Context*>(reference);
    switch (message) {
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(control, &paint);
        paint_compact_progress(control, dc, ui);
        EndPaint(control, &paint);
        return 0;
    }
    case WM_PRINT:
        if (!(lp & PRF_CLIENT)) return 0;
        [[fallthrough]];
    case WM_PRINTCLIENT:
        paint_compact_progress(control, reinterpret_cast<HDC>(wp), ui);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_NCDESTROY:
        RemoveWindowSubclass(control, compact_progress_proc, id);
        break;
    }
    return DefSubclassProc(control, message, wp, lp);
}
}

void style_compact_progress(const Context& ui, HWND control) noexcept {
    style_progress(ui, control);
    if (!SetWindowSubclass(control, compact_progress_proc, compactProgressId, reinterpret_cast<DWORD_PTR>(&ui)))
        return;
    // The progress HWND keeps its native range and accessibility provider.
    if (has_native_control_edge(control)) {
        clear_native_control_edge(control);
        SetWindowPos(control, nullptr, 0, 0, 0, 0,
                     SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
}

DetailImages::~DetailImages() {
    if (images_) ImageList_Destroy(images_);
}

bool DetailImages::reset(HWND list, UINT dpi, int row) noexcept {
    const int icon = scale(metrics::fileIcon, dpi);
    // A native report list adds one physical pixel to each small-image slot.
    return reset_size(list, icon, scale(row, dpi) - 1, LVSIL_SMALL);
}

bool DetailImages::reset_icons(HWND list, UINT dpi, int iconDip) noexcept {
    const int icon = scale(iconDip, dpi);
    return reset_size(list, icon, icon, LVSIL_NORMAL);
}

bool DetailImages::reset_size(HWND list, int icon, int slot, int kind) noexcept {
    if (!icon || slot < icon) return false;
    const auto images = ImageList_Create(icon, slot, ILC_COLOR32, 0, 4);
    if (!images) return false;
    const auto previous = images_;
    images_ = images;
    icon_ = icon;
    slot_ = slot;
    ListView_SetImageList(list, images_, kind);
    if (previous) ImageList_Destroy(previous);
    return true;
}

int DetailImages::add(HICON source) const noexcept {
    if (!images_ || !source) return -1;
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = icon_;
    info.bmiHeader.biHeight = -slot_;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    void* blackBits = nullptr;
    void* whiteBits = nullptr;
    const auto black = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &blackBits, nullptr, 0);
    const auto white = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &whiteBits, nullptr, 0);
    const auto dc = CreateCompatibleDC(nullptr);
    const auto draw = [&](HBITMAP bitmap, COLORREF background) {
        const auto old = SelectObject(dc, bitmap);
        if (!old || old == HGDI_ERROR) return false;
        fill(dc, {0, 0, icon_, slot_}, background);
        const bool drawn = DrawIconEx(dc, 0, (slot_ - icon_) / 2, source, icon_, icon_, 0, nullptr, DI_NORMAL) != FALSE;
        SelectObject(dc, old);
        return drawn;
    };
    int index = -1;
    if (black && white && dc && draw(black, RGB(0, 0, 0)) && draw(white, RGB(255, 255, 255))) {
        // Recover premultiplied BGRA from composites over black and white.
        GdiFlush();
        auto* darkPixel = static_cast<unsigned char*>(blackBits);
        const auto* lightPixel = static_cast<const unsigned char*>(whiteBits);
        for (int i = 0; i < icon_ * slot_; ++i, darkPixel += 4, lightPixel += 4) {
            const int transparency = std::max({0, lightPixel[0] - darkPixel[0], lightPixel[1] - darkPixel[1],
                                               lightPixel[2] - darkPixel[2]});
            darkPixel[3] = static_cast<unsigned char>(255 - transparency);
        }
        index = ImageList_Add(images_, black, nullptr);
    }
    if (dc) DeleteDC(dc);
    if (white) DeleteObject(white);
    if (black) DeleteObject(black);
    return index;
}

} // namespace fw3::ui
