#include "android_toolbar.hpp"
#include "transfer.hpp"

#include <commctrl.h>
#include <windowsx.h>
#include <algorithm>
#include <array>

namespace fw3::transfer {
namespace {
constexpr wchar_t toolbarClass[] = L"FW3AndroidRemoteToolbar";
enum Command { back = 1, home, options, fullscreen, minimize, closeViewer, recent, keyboardSettings, escapeAsBack };
constexpr UINT forwardKey = WM_APP + 1;
constexpr UINT invokeCommand = WM_APP + 2;
constexpr UINT_PTR mouseButtonSubclass = 1;

struct Tool {
    UINT command;
    const wchar_t* label;
    ui::ToolIcon icon;
};

constexpr std::array tools{
    Tool{back, L"Android 뒤로", ui::ToolIcon::previous},
    Tool{home, L"Android 홈", ui::ToolIcon::explorer},
    Tool{options, L"Android 원격 설정", ui::ToolIcon::settings},
    Tool{fullscreen, L"전체 화면 (F11)", ui::ToolIcon::fullscreen},
    Tool{minimize, L"최소화", ui::ToolIcon::minimize},
    Tool{closeViewer, L"연결 끊기", ui::ToolIcon::close},
};

bool press_key(HWND viewer, WORD key, WORD modifier = 0) noexcept {
    if (GetForegroundWindow() != viewer && !SetForegroundWindow(viewer)) return false;
    if (GetForegroundWindow() != viewer || (GetAsyncKeyState(VK_CONTROL) & 0x8000) ||
        (GetAsyncKeyState(VK_SHIFT) & 0x8000) || (GetAsyncKeyState(VK_MENU) & 0x8000)) return false;
    std::array<INPUT, 4> events{};
    UINT count{};
    const auto layout = GetKeyboardLayout(GetWindowThreadProcessId(viewer, nullptr));
    const auto add = [&](WORD code, DWORD flags) {
        auto& event = events[count++];
        event.type = INPUT_KEYBOARD;
        const auto scan = MapVirtualKeyExW(code, MAPVK_VK_TO_VSC_EX, layout);
        if (scan) {
            event.ki.wScan = static_cast<WORD>(scan & 0xff);
            flags |= KEYEVENTF_SCANCODE;
            if ((scan & 0xff00) == 0xe000) flags |= KEYEVENTF_EXTENDEDKEY;
        } else {
            event.ki.wVk = code;
        }
        event.ki.dwFlags = flags;
    };
    if (modifier) add(modifier, 0);
    add(key, 0);
    add(key, KEYEVENTF_KEYUP);
    if (modifier) add(modifier, KEYEVENTF_KEYUP);
    return SendInput(count, events.data(), sizeof(INPUT)) == count;
}
}

struct AndroidToolbar::State {
    HWND viewer{}, toolbar{}, pressedButton{};
    ui::Context appearance;
    ui::Theme theme{};
    std::array<HWND, tools.size()> buttons{};
    RECT last{};
    UINT dpi{};
    int openPixels{}, offset{};
    bool shown{}, full{}, menuActive{}, dragging{};
    bool escBack{true}, heldEscape{}, heldLanguage{};
    int dragOffset{};
    ULONGLONG collapseAfter{}, hoverSince{};

    State(HWND video, ui::Theme selected) : viewer(video), theme(selected) {}
    inline static State* keyboardOwner{};
    inline static HHOOK keyboardHook{};
    ~State() {
        watch_keyboard(false);
        if (toolbar) DestroyWindow(toolbar);
    }

    static LRESULT CALLBACK keys(int code, WPARAM message, LPARAM parameter) {
        const auto state = keyboardOwner;
        if (code != HC_ACTION || !state || GetForegroundWindow() != state->viewer)
            return CallNextHookEx(nullptr, code, message, parameter);
        const auto& key = *reinterpret_cast<const KBDLLHOOKSTRUCT*>(parameter);
        if (key.flags & LLKHF_INJECTED) return CallNextHookEx(nullptr, code, message, parameter);
        const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        const bool plain = !(GetAsyncKeyState(VK_SHIFT) & 0x8000) && !(GetAsyncKeyState(VK_CONTROL) & 0x8000);
        const auto layout = GetKeyboardLayout(GetWindowThreadProcessId(state->viewer, nullptr));
        const bool korean = PRIMARYLANGID(LOWORD(reinterpret_cast<ULONG_PTR>(layout))) == LANG_KOREAN;
        const bool language = key.vkCode == VK_HANGUL || (korean && key.vkCode == VK_RMENU);
        if (language && ((down && plain) || (!down && state->heldLanguage))) {
            state->heldLanguage = down;
            if (!down) PostMessageW(state->toolbar, forwardKey, VK_SPACE, VK_LSHIFT);
            return 1;
        }
        if (key.vkCode == VK_ESCAPE && ((down && state->escBack && plain && !(key.flags & LLKHF_ALTDOWN)) ||
                                       (!down && state->heldEscape))) {
            state->heldEscape = down;
            if (!down) PostMessageW(state->toolbar, forwardKey, L'B', VK_LMENU);
            return 1;
        }
        return CallNextHookEx(nullptr, code, message, parameter);
    }

    void watch_keyboard(bool active) noexcept {
        if (active) {
            if (!keyboardHook) keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, keys, GetModuleHandleW(nullptr), 0);
            if (keyboardHook) keyboardOwner = this;
        } else if (keyboardOwner == this) {
            keyboardOwner = nullptr;
            UnhookWindowsHookEx(keyboardHook);
            keyboardHook = nullptr;
            heldEscape = heldLanguage = false;
        }
    }

    int grip() const noexcept { return ui::ToolbarLayout::grip_width(appearance); }
    int button_size() const noexcept { return appearance.px(ui::metrics::toolbarButton); }
    int toolbar_height() const noexcept { return button_size() + appearance.px(6); }
    int toolbar_width() const noexcept { return grip() + static_cast<int>(buttons.size()) * button_size() + appearance.px(4); }

    bool is_fullscreen() const noexcept {
        MONITORINFO info{sizeof(info)};
        RECT bounds{};
        return GetMonitorInfoW(MonitorFromWindow(viewer, MONITOR_DEFAULTTONEAREST), &info) &&
               GetWindowRect(viewer, &bounds) && !(GetWindowLongPtrW(viewer, GWL_STYLE) & WS_CAPTION) &&
               bounds.left <= info.rcMonitor.left && bounds.top <= info.rcMonitor.top &&
               bounds.right >= info.rcMonitor.right && bounds.bottom >= info.rcMonitor.bottom;
    }

    void style() {
        dpi = GetDpiForWindow(viewer);
        (void)appearance.update_resources(dpi ? dpi : USER_DEFAULT_SCREEN_DPI, theme);
        appearance.apply_window_theme(toolbar);
        full = is_fullscreen();
        for (size_t index = 0; index < buttons.size(); ++index) {
            const auto& tool = tools[index];
            const auto icon = tool.command == fullscreen && full ? ui::ToolIcon::exitFullscreen : tool.icon;
            (void)ui::style_tool_button(buttons[index], appearance, icon, ui::ToolLabel::iconOnly);
        }
        update_fullscreen_button();
        appearance.release_previous_fonts();
        SetRectEmpty(&last);
        InvalidateRect(toolbar, nullptr, TRUE);
    }

    void update_fullscreen_button() {
        const auto button = buttons[3];
        const auto label = full ? L"창으로 보기 (F11)" : L"전체 화면 (F11)";
        SetWindowTextW(button, label);
        ui::update_tooltip(button, label);
        (void)ui::style_tool_button(button, appearance, full ? ui::ToolIcon::exitFullscreen : ui::ToolIcon::fullscreen,
                                    ui::ToolLabel::iconOnly);
    }

    bool video_bounds(RECT& area) const noexcept {
        if (!IsWindowVisible(viewer) || IsIconic(viewer) || GetClientRect(viewer, &area) == FALSE) return false;
        POINT corner{area.left, area.top};
        if (!ClientToScreen(viewer, &corner)) return false;
        OffsetRect(&area, corner.x, corner.y);
        return !IsRectEmpty(&area);
    }

    void update() {
        const auto foreground = GetForegroundWindow();
        watch_keyboard(foreground == viewer);
        RECT area{};
        const bool interactive = menuActive || dragging || pressedButton;
        if (!video_bounds(area) || (foreground != viewer && foreground != toolbar && !interactive)) {
            if (shown) ShowWindow(toolbar, SW_HIDE);
            shown = false;
            openPixels = 0;
            hoverSince = 0;
            return;
        }
        if (dpi != GetDpiForWindow(viewer)) style();
        const bool newFull = is_fullscreen();
        if (full != newFull) {
            full = newFull;
            update_fullscreen_button();
        }
        const int width = toolbar_width();
        const auto travel = static_cast<int>(std::max(0L, (area.right - area.left - width) / 2));
        const int centered = (area.left + area.right - width) / 2;
        offset = std::clamp(offset, -travel, travel);
        const int x = centered + offset;
        const int strip = appearance.px(6);
        const int height = toolbar_height();
        const int handleWidth = appearance.px(72);
        const int handleX = x + (width - handleWidth) / 2;
        POINT pointer{};
        GetCursorPos(&pointer);
        const RECT hover = openPixels > strip ? RECT{x, area.top, x + width, area.top + openPixels + 1}
            : RECT{handleX, area.top, handleX + handleWidth, area.top + strip + 2};
        const auto now = GetTickCount64();
        if (interactive || (openPixels > strip && PtInRect(&hover, pointer))) {
            collapseAfter = now + 600;
        } else if (PtInRect(&hover, pointer)) {
            if (!hoverSince) hoverSince = now;
            if (now - hoverSince >= 120) collapseAfter = now + 600;
        } else {
            hoverSince = 0;
        }
        const int target = now < collapseAfter ? height : strip;
        const int step = appearance.px(9);
        openPixels = std::clamp(target, std::max(strip, openPixels - step), std::max(strip, openPixels + step));
        const bool folded = openPixels == strip;
        const int left = folded ? handleX : x;
        const RECT desired{left, area.top, left + (folded ? handleWidth : width), area.top + openPixels};
        if (shown && EqualRect(&last, &desired)) return;
        last = desired;
        SetWindowPos(toolbar, HWND_TOPMOST, desired.left, desired.top, desired.right - desired.left, openPixels,
                     SWP_NOACTIVATE | SWP_SHOWWINDOW);
        shown = true;
        int next = grip();
        const int top = openPixels - height + appearance.px(3);
        for (const auto control : buttons) {
            if (!folded) ui::place(control, {next, top, next + button_size(), top + button_size()});
            ShowWindow(control, folded ? SW_HIDE : SW_SHOWNA);
            next += button_size();
        }
        InvalidateRect(toolbar, nullptr, FALSE);
    }

    void show_options() {
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        AppendMenuW(menu, MF_STRING, recent, L"최근 앱");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (escBack ? MF_CHECKED : 0), escapeAsBack, L"Esc로 Android 뒤로 가기");
        AppendMenuW(menu, MF_STRING, keyboardSettings, L"Android 물리 키보드 설정");
        RECT anchor{};
        GetWindowRect(buttons[2], &anchor);
        menuActive = true;
        const auto choice = ui::track_popup_menu(appearance, menu, TPM_RETURNCMD, anchor.left, anchor.bottom, toolbar,
            {{recent, ui::ToolIcon::tiles}, {escapeAsBack, ui::ToolIcon::previous},
             {keyboardSettings, ui::ToolIcon::settings}});
        DestroyMenu(menu);
        menuActive = false;
        if (choice) PostMessageW(toolbar, invokeCommand, choice, 0);
    }

    void command(UINT chosen) {
        switch (chosen) {
        case back: (void)press_key(viewer, 'B', VK_LMENU); break;
        case home: (void)press_key(viewer, 'H', VK_LMENU); break;
        case options: show_options(); break;
        case fullscreen: (void)press_key(viewer, VK_F11); break;
        case minimize: ShowWindowAsync(viewer, SW_MINIMIZE); break;
        case closeViewer: PostMessageW(viewer, WM_CLOSE, 0, 0); break;
        case recent: (void)press_key(viewer, 'S', VK_LMENU); break;
        case keyboardSettings: (void)press_key(viewer, 'K', VK_LMENU); break;
        case escapeAsBack: escBack = !escBack; break;
        default: break;
        }
    }

    void move_grip() {
        POINT point{};
        RECT target{};
        if (!GetCursorPos(&point) || !video_bounds(target)) return;
        offset = point.x - dragOffset - (target.left + target.right - toolbar_width()) / 2;
        update();
    }

    static LRESULT CALLBACK button_mouse(HWND control, UINT message, WPARAM w, LPARAM l,
                                         UINT_PTR id, DWORD_PTR reference) {
        const auto state = reinterpret_cast<State*>(reference);
        switch (message) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_LBUTTONDOWN:
        case WM_LBUTTONDBLCLK:
            if (IsWindowEnabled(control)) {
                state->pressedButton = control;
                SetCapture(control);
                SendMessageW(control, BM_SETSTATE, TRUE, 0);
            }
            return 0;
        case WM_LBUTTONUP:
            if (state->pressedButton == control) {
                state->pressedButton = nullptr;
                SendMessageW(control, BM_SETSTATE, FALSE, 0);
                if (GetCapture() == control) ReleaseCapture();
                RECT area{};
                GetClientRect(control, &area);
                if (PtInRect(&area, {GET_X_LPARAM(l), GET_Y_LPARAM(l)}))
                    PostMessageW(state->toolbar, invokeCommand, GetDlgCtrlID(control), 0);
            }
            return 0;
        case WM_CAPTURECHANGED:
        case WM_CANCELMODE:
            if (state->pressedButton == control) {
                state->pressedButton = nullptr;
                SendMessageW(control, BM_SETSTATE, FALSE, 0);
            }
            break;
        case BM_CLICK:
            if (IsWindowEnabled(control)) PostMessageW(state->toolbar, invokeCommand, GetDlgCtrlID(control), 0);
            return 0;
        case WM_NCDESTROY:
            if (state->pressedButton == control) state->pressedButton = nullptr;
            RemoveWindowSubclass(control, button_mouse, id);
            break;
        default: break;
        }
        return DefSubclassProc(control, message, w, l);
    }

    static LRESULT CALLBACK procedure(HWND window, UINT message, WPARAM w, LPARAM l) {
        if (message == WM_NCCREATE) {
            const auto source = reinterpret_cast<CREATESTRUCTW*>(l);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(source->lpCreateParams));
        }
        const auto state = reinterpret_cast<State*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (!state) return DefWindowProcW(window, message, w, l);
        switch (message) {
        case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
        case WM_ERASEBKGND: return 1;
        case WM_TIMER: state->update(); return 0;
        case forwardKey: (void)press_key(state->viewer, static_cast<WORD>(w), static_cast<WORD>(l)); return 0;
        case invokeCommand: state->command(static_cast<UINT>(w)); return 0;
        case WM_COMMAND:
            if (HIWORD(w) == BN_CLICKED) PostMessageW(window, invokeCommand, LOWORD(w), 0);
            return 0;
        case WM_MOUSEMOVE:
            if (state->dragging) state->move_grip();
            else state->update();
            return 0;
        case WM_LBUTTONDOWN:
            if (state->openPixels <= state->appearance.px(6)) {
                state->collapseAfter = GetTickCount64() + 600;
                state->update();
            } else if (state->openPixels >= state->toolbar_height() && GET_X_LPARAM(l) < state->grip()) {
                state->dragOffset = GET_X_LPARAM(l);
                SetCapture(window);
                state->dragging = GetCapture() == window;
            }
            return 0;
        case WM_LBUTTONUP:
            if (state->dragging) ReleaseCapture();
            return 0;
        case WM_CAPTURECHANGED: state->dragging = false; return 0;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            HDC dc = BeginPaint(window, &paint);
            RECT bounds{};
            GetClientRect(window, &bounds);
            if (state->openPixels <= state->appearance.px(6)) {
                ui::fill(dc, bounds, state->appearance.colors().muted);
            } else {
                ui::paint_toolbar(dc, bounds, state->appearance, {});
                RECT grip = bounds;
                grip.right = state->grip();
                ui::ToolbarLayout::paint_grip(dc, grip, state->appearance, state->appearance.colors().muted);
            }
            EndPaint(window, &paint);
            return 0;
        }
        case WM_NCDESTROY: state->toolbar = nullptr; break;
        default: break;
        }
        return DefWindowProcW(window, message, w, l);
    }

    void create() {
        const auto instance = GetModuleHandleW(nullptr);
        WNDCLASSW cls{};
        cls.lpfnWndProc = procedure;
        cls.hInstance = instance;
        cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        cls.lpszClassName = toolbarClass;
        if (!RegisterClassW(&cls) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
            throw Error{L"Android 원격 툴바를 등록하지 못했습니다."};
        toolbar = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, toolbarClass, L"Android 원격 화면 제어",
            WS_POPUP | WS_CLIPCHILDREN, 0, 0, 0, 0, viewer, nullptr, instance, this);
        if (!toolbar) throw Error{L"Android 원격 툴바를 열지 못했습니다."};
        for (size_t index = 0; index < tools.size(); ++index) {
            const auto& tool = tools[index];
            auto control = CreateWindowExW(0, L"BUTTON", tool.label, WS_CHILD | WS_TABSTOP | BS_PUSHBUTTON,
                0, 0, 0, 0, toolbar, reinterpret_cast<HMENU>(static_cast<INT_PTR>(tool.command)), instance, nullptr);
            if (!control) throw Error{L"Android 툴바 버튼을 만들지 못했습니다."};
            buttons[index] = control;
            if (!SetWindowSubclass(control, button_mouse, mouseButtonSubclass, reinterpret_cast<DWORD_PTR>(this)))
                throw Error{L"Android 툴바 버튼의 입력을 초기화하지 못했습니다."};
            ui::add_tooltip(control, tool.label);
        }
        style();
        collapseAfter = GetTickCount64() + 2600;
        SetTimer(toolbar, 1, 40, nullptr);
        update();
    }
};

AndroidToolbar::AndroidToolbar(HWND viewer, ui::Theme theme)
    : state_(std::make_unique<State>(viewer, theme)) { state_->create(); }
AndroidToolbar::~AndroidToolbar() = default;
void AndroidToolbar::set_theme(ui::Theme theme) {
    if (state_->toolbar && state_->theme != theme) { state_->theme = theme; state_->style(); }
}
bool AndroidToolbar::attached() const noexcept { return state_->toolbar && IsWindow(state_->viewer); }

HWND android_viewer_window(HANDLE process) noexcept {
    struct Search { DWORD pid; HWND viewer{}; } search{GetProcessId(process)};
    if (!search.pid) return nullptr;
    EnumWindows([](HWND candidate, LPARAM target) -> BOOL {
        auto& state = *reinterpret_cast<Search*>(target);
        DWORD pid{};
        GetWindowThreadProcessId(candidate, &pid);
        if (pid != state.pid || !IsWindowVisible(candidate) || GetWindowTextLengthW(candidate) == 0) return TRUE;
        state.viewer = candidate;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.viewer;
}
}
