#include "Fw3Toast.hpp"
#include "Fw3Paint.hpp"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace fw3::ui {
namespace {

constexpr wchar_t toastClass[] = L"FW3CompletionToast";
constexpr int closeCommand = 1, actionCommand = 2, cardHeight = 146, cardWidth = 362, actionHeight = 36;
constexpr UINT_PTR timeout = 1;
constexpr UINT displayTime = 5000;
constexpr UINT messageFormat = DT_LEFT | DT_WORDBREAK | DT_NOPREFIX;

// Match rounded_face's pixel centers. GDI's ellipse region can differ by one
// pixel between reflected corners at fractional scale factors.
HRGN toast_region(int width, int height, int radius) noexcept {
    radius = std::min({radius, width / 2, height / 2});
    auto region = CreateRectRgn(0, radius, width, height - radius);
    auto band = CreateRectRgn(0, 0, 0, 0);
    bool ok = region && band;
    for (int y = 0; ok && y < radius; ++y) {
        const double dy = radius - y - .5;
        const int inset = static_cast<int>(radius - std::sqrt(radius * radius - dy * dy) + .5);
        for (const int row : {y, height - 1 - y}) {
            if (!SetRectRgn(band, inset, row, width - inset, row + 1) ||
                CombineRgn(region, region, band, RGN_OR) == ERROR) {
                ok = false;
                break;
            }
        }
    }
    if (band) DeleteObject(band);
    if (!ok && region) DeleteObject(region);
    return ok ? region : nullptr;
}

COLORREF tint(COLORREF base, COLORREF accent) noexcept {
    const auto channel = [](int background, int foreground) { return (background * 5 + foreground) / 6; };
    return RGB(channel(GetRValue(base), GetRValue(accent)), channel(GetGValue(base), GetGValue(accent)),
               channel(GetBValue(base), GetBValue(accent)));
}

std::wstring accessible_title(const CompletionNotice& notice) {
    auto title = notice.title + L" · " + notice.detail;
    if (!notice.message.empty()) title += L" · " + notice.message;
    for (const auto& metric : notice.metrics)
        if (!metric.label.empty() || !metric.value.empty()) title += L" · " + metric.label + L" " + metric.value;
    return title;
}

void format_metric(CompletionNotice::Metric& metric) {
    if (metric.count) {
        const auto& count = *metric.count;
        metric.value = count.format ? count.format(count.total) : std::to_wstring(count.total) + count.suffix;
    } else if (metric.rate && metric.rate->format) {
        metric.value = metric.rate->format(metric.rate->amount, metric.rate->seconds);
    }
}

bool merge_metric(CompletionNotice::Metric& metric, const CompletionNotice::Metric& incoming) {
    if (metric.count && incoming.count && metric.count->suffix == incoming.count->suffix &&
        metric.count->format == incoming.count->format) {
        metric.count->total += incoming.count->total;
    } else if (metric.rate && incoming.rate && metric.rate->format == incoming.rate->format) {
        metric.rate->amount += incoming.rate->amount;
        metric.rate->seconds += incoming.rate->seconds;
    } else {
        return false;
    }
    format_metric(metric);
    return true;
}

} // namespace

CompletionToasts::~CompletionToasts() { clear(); }

void CompletionToasts::push(HWND anchor, Theme theme, CompletionNotice notice) {
    anchor_ = anchor;
    theme_ = theme;
    if (!notice.group.empty()) {
        const auto pending = std::ranges::find(notices_,notice.group,&CompletionNotice::group);
        if (pending != notices_.end()) {
            bool updated{};
            for (size_t i = 0; i < notice.metrics.size(); ++i)
                updated |= merge_metric(pending->metrics[i], notice.metrics[i]);
            if (updated && !notice.detail.empty()) pending->detail = std::move(notice.detail);
            const bool messageChanged = !notice.message.empty() && notice.message != pending->message;
            if (messageChanged) pending->message = std::move(notice.message);
            if ((updated || messageChanged) && window_ && pending == notices_.begin()) {
                if (messageChanged && !layout()) {
                    clear();
                    return;
                }
                const auto title = accessible_title(*pending);
                SetWindowTextW(window_,title.c_str());
                InvalidateRect(window_,nullptr,FALSE);
                NotifyWinEvent(EVENT_OBJECT_NAMECHANGE,window_,OBJID_WINDOW,CHILDID_SELF);
            }
            return;
        }
    }
    for (auto& metric : notice.metrics) format_metric(metric);
    notices_.push_back(std::move(notice));
    if (!window_) show_next();
}

void CompletionToasts::clear() noexcept {
    if (window_) DestroyWindow(window_);
    notices_.clear();
}

void CompletionToasts::dismiss() {
    DestroyWindow(window_);
    notices_.pop_front();
    if (!notices_.empty()) show_next();
}

void CompletionToasts::activate() {
    auto action = std::move(notices_.front().action);
    dismiss();
    if (action) action();
}

void CompletionToasts::show_next() {
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW klass{};
    klass.hInstance = instance;
    klass.lpszClassName = toastClass;
    klass.lpfnWndProc = procedure;
    klass.style = CS_DROPSHADOW;
    klass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    if (!RegisterClassW(&klass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        clear();
        return;
    }

    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromWindow(anchor_, MONITOR_DEFAULTTONEAREST), &monitor)) {
        clear();
        return;
    }
    const auto& notice = notices_.front();
    const auto accessible = accessible_title(notice);
    const auto window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
                                         toastClass, accessible.c_str(), WS_POPUP | WS_CLIPCHILDREN,
                                         monitor.rcWork.left, monitor.rcWork.top, 1, 1,
                                         nullptr, nullptr, instance, this);
    if (!window || !ui_.update_resources(GetDpiForWindow(window), theme_)) {
        clear();
        return;
    }
    ui_.release_previous_fonts();
    close_ = CreateWindowExW(0, L"BUTTON", L"닫기", WS_CHILD | WS_VISIBLE, 0, 0, 0, 0,
                            window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(closeCommand)), instance, nullptr);
    if (close_) {
        (void)style_tool_button(close_, ui_, ToolIcon::close, ToolLabel::iconOnly);
        add_tooltip(close_, L"닫기");
    }

    if (notice.action) {
        const auto action = CreateWindowExW(0, L"BUTTON", notice.actionLabel.c_str(), WS_CHILD | WS_VISIBLE,
                                            0, 0, 0, 0, window,
                                            reinterpret_cast<HMENU>(static_cast<INT_PTR>(actionCommand)), instance, nullptr);
        if (action) (void)style_tool_button(action, ui_, ToolIcon::explorer);
    }
    if (!layout() || (notice.autoDismiss && !SetTimer(window, timeout, displayTime, nullptr))) {
        clear();
        return;
    }
    NotifyWinEvent(EVENT_SYSTEM_ALERT, window, OBJID_WINDOW, CHILDID_SELF);
}

bool CompletionToasts::layout() {
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetMonitorInfoW(MonitorFromWindow(anchor_, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
    const auto& notice = notices_.front();
    const int margin = ui_.px(space::lg);
    const int width = std::min(ui_.px(cardWidth), static_cast<int>(monitor.rcWork.right - monitor.rcWork.left) - 2 * margin);
    if (width <= 0) return false;
    messageHeight_ = 0;
    if (!notice.message.empty()) {
        messageHeight_ = ui_.px(40);
        if (const HDC dc = GetDC(window_)) {
            RECT message{0, 0, std::max(1, width - 2 * margin), 0};
            const auto previous = SelectObject(dc, ui_.font());
            DrawTextW(dc, notice.message.c_str(), -1, &message, messageFormat | DT_CALCRECT);
            SelectObject(dc, previous);
            ReleaseDC(window_, dc);
            messageHeight_ = message.bottom + ui_.px(space::sm);
        }
    }
    const int height = ui_.px(cardHeight + (notice.action ? actionHeight : 0)) + messageHeight_;
    if (!ui_.high_contrast()) {
        const auto region = toast_region(width, height, ui_.px(12));
        if (region && !SetWindowRgn(window_, region, FALSE)) DeleteObject(region);
    }
    if (close_) {
        const int size = ui_.px(metrics::toolbarButton);
        place(close_, {width - ui_.px(space::sm) - size, ui_.px(space::sm), width - ui_.px(space::sm), ui_.px(space::sm) + size});
    }
    if (const auto action = GetDlgItem(window_, actionCommand)) {
        const int right = width - margin;
        const int top = ui_.px(cardHeight - 6) + messageHeight_;
        place(action, {std::max(margin, right - ui_.px(124)), top, right, top + ui_.px(metrics::toolbarButton)});
    }
    return SetWindowPos(window_, HWND_TOPMOST, monitor.rcWork.right - margin - width, monitor.rcWork.bottom - margin - height,
                        width, height, SWP_NOACTIVATE | SWP_SHOWWINDOW) != FALSE;
}

void CompletionToasts::paint(HDC dc) const noexcept {
    if (notices_.empty()) return;
    RECT area{};
    GetClientRect(window_, &area);
    const auto& colors = ui_.colors();
    if (ui_.high_contrast()) {
        fill(dc, area, colors.surface);
        frame(dc, area, colors.text, ui_.px(1));
    } else {
        fill(dc, area, colors.border);
        detail::rounded_face(dc, area, ui_, colors.surface, colors.border, ui_.px(12), ui_.px(1));
    }

    const auto badge = ui_.rect(16, 17, 56, 57);
    const auto badgeFill = ui_.high_contrast() ? colors.surface : tint(colors.surface, colors.positive);
    detail::rounded_face(dc, badge, ui_, badgeFill, badgeFill, ui_.px(20), ui_.px(1));
    if (const auto pen = CreatePen(PS_SOLID, ui_.px(2), colors.positive)) {
        const auto previous = SelectObject(dc, pen);
        const POINT check[]{{ui_.px(28), ui_.px(37)}, {ui_.px(34), ui_.px(43)}, {ui_.px(45), ui_.px(31)}};
        Polyline(dc, check, static_cast<int>(std::size(check)));
        SelectObject(dc, previous);
        DeleteObject(pen);
    }

    const auto& notice = notices_.front();
    ui_.text(dc, {ui_.px(68), ui_.px(14), area.right - ui_.px(40), ui_.px(42)},
             notice.title.c_str(), Type::title, colors.text);
    ui_.text(dc, {ui_.px(68), ui_.px(42), area.right - ui_.px(space::lg), ui_.px(63)},
             notice.detail.c_str(), Type::body, colors.muted);
    if (messageHeight_)
        ui_.text(dc, {ui_.px(space::lg), ui_.px(68), area.right - ui_.px(space::lg), ui_.px(76) + messageHeight_},
                 notice.message.c_str(), Type::body, colors.text, messageFormat);

    const RECT strip{ui_.px(space::lg), ui_.px(77) + messageHeight_,
                     area.right - ui_.px(space::lg), ui_.px(130) + messageHeight_};
    detail::rounded_face(dc, strip, ui_, colors.subtle, colors.line, ui_.px(7), ui_.px(1));
    const auto count = std::ranges::count_if(notice.metrics,[](const auto& metric) {
        return !metric.label.empty() || !metric.value.empty();
    });
    if (!count) return;
    const auto cell = (strip.right - strip.left) / static_cast<LONG>(count);
    LONG left = strip.left;
    for (const auto& metric : notice.metrics) {
        if (metric.label.empty() && metric.value.empty()) continue;
        const LONG right = left + cell;
        if (left != strip.left) fill(dc, {left, strip.top + ui_.px(11), left + ui_.px(1), strip.bottom - ui_.px(11)}, colors.line);
        constexpr UINT centered = DT_CENTER | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX;
        ui_.text(dc, {left + ui_.px(space::xs), strip.top + ui_.px(7), right - ui_.px(space::xs), strip.top + ui_.px(26)},
                 metric.label.c_str(), Type::caption, colors.muted, centered);
        ui_.text(dc, {left + ui_.px(space::xs), strip.top + ui_.px(25), right - ui_.px(space::xs), strip.top + ui_.px(47)},
                 metric.value.c_str(), Type::strong, colors.text, centered);
        left = right;
    }
}

LRESULT CALLBACK CompletionToasts::procedure(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    auto* toast = reinterpret_cast<CompletionToasts*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        toast = static_cast<CompletionToasts*>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams);
        toast->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(toast));
    }
    if (!toast) return DefWindowProcW(window, message, wp, lp);
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_SETCURSOR:
        if (reinterpret_cast<HWND>(wp) == window && LOWORD(lp) == HTCLIENT && toast->notices_.front().action) {
            SetCursor(LoadCursorW(nullptr, IDC_HAND));
            return TRUE;
        }
        break;
    case WM_LBUTTONDOWN:
        if (toast->notices_.front().action) {
            SetCapture(window);
            toast->pressed_ = GetCapture() == window;
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (toast->pressed_) {
            const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            RECT area{};
            GetClientRect(window, &area);
            toast->pressed_ = false;
            ReleaseCapture();
            if (PtInRect(&area, point)) toast->activate();
            return 0;
        }
        break;
    case WM_CAPTURECHANGED:
        toast->pressed_ = false;
        break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(window, &paint);
        toast->paint(dc);
        EndPaint(window, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        toast->paint(reinterpret_cast<HDC>(wp));
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == closeCommand) { toast->dismiss(); return 0; }
        if (LOWORD(wp) == actionCommand && toast->notices_.front().action) { toast->activate(); return 0; }
        break;
    case WM_TIMER:
        if (wp == timeout && toast->notices_.front().autoDismiss) { toast->dismiss(); return 0; }
        break;
    case WM_CLOSE: toast->dismiss(); return 0;
    case WM_NCDESTROY:
        KillTimer(window, timeout);
        toast->window_ = toast->close_ = nullptr;
        toast->pressed_ = false;
        SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        break;
    }
    return DefWindowProcW(window, message, wp, lp);
}

} // namespace fw3::ui
