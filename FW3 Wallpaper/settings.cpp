#include "settings.hpp"
#include "clock_art.hpp"
#include "desktop.hpp"

#include <shlobj.h>
#include <algorithm>
#include <filesystem>

namespace ui = fw3::ui;
namespace {
constexpr wchar_t windowClass[] = L"FW3.Wallpaper.Settings.v1";
constexpr WORD settingsId = 101, applyId = 102, monitorId = 104;
constexpr WORD firstSwitchId = 110, durationId = 114;
constexpr WORD frameRateId = 115;
constexpr UINT lightId = 201, darkId = 202;
constexpr unsigned switchFlags[]{showYear, showMonthDay, showWeekday, use12Hour};
constexpr const wchar_t* switchNames[]{L"연도 표시", L"월일 표시", L"요일 표시", L"24시간 표시"};

std::filesystem::path preferences_path() {
    PWSTR documents = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &documents))) return {};
    std::filesystem::path path(documents);
    CoTaskMemFree(documents);
    return path / L"FW3 Data" / L"FW3 Wallpaper" / L"settings.ini";
}
}

void Preferences::load() {
    const auto path = preferences_path();
    if (path.empty()) return;
    theme = GetPrivateProfileIntW(L"Interface", L"Dark", 1, path.c_str()) ? ui::Theme::dark : ui::Theme::light;
    clock.flags = GetPrivateProfileIntW(L"Clock", L"CalendarFields", 0, path.c_str()) & calendarOptions;
    if (GetPrivateProfileIntW(L"Clock", L"Use12Hour", 0, path.c_str())) clock.flags |= use12Hour;
    const unsigned duration = GetPrivateProfileIntW(L"Clock", L"FlipMs", defaultFlipMs, path.c_str());
    clock.flipMs = duration >= minimumFlipMs && duration <= maximumFlipMs ? duration : defaultFlipMs;
    const unsigned frameRate = GetPrivateProfileIntW(L"Clock", L"FrameRate", defaultFrameRate, path.c_str());
    clock.frameRate = frame_rate_code(frameRate) ? frameRate : defaultFrameRate;
    wchar_t monitor[512]{};
    GetPrivateProfileStringW(L"Clock", L"Monitor", L"", monitor, ARRAYSIZE(monitor), path.c_str());
    monitorId = monitor;
}

bool Preferences::save() const {
    const auto path = preferences_path();
    if (path.empty()) return false;
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (error) return false;
    auto temporary = path;
    temporary += L".tmp";
    const std::wstring contents = std::wstring(L"\xfeff[Interface]\r\nDark=") +
        (theme == ui::Theme::dark ? L"1" : L"0") + L"\r\n[Clock]\r\nUse12Hour=" +
        ((clock.flags & use12Hour) ? L"1" : L"0") + L"\r\nCalendarFields=" +
        std::to_wstring(clock.flags & calendarOptions) + L"\r\nFlipMs=" + std::to_wstring(clock.flipMs) +
        L"\r\nFrameRate=" + std::to_wstring(clock.frameRate) +
        L"\r\nMonitor=" + monitorId + L"\r\n";
    const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const auto size = static_cast<DWORD>(contents.size() * sizeof(wchar_t));
    DWORD written{};
    const bool saved = WriteFile(file, contents.data(), size, &written, nullptr) && written == size;
    CloseHandle(file);
    if (saved && MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(temporary.c_str());
    return false;
}

SettingsWindow::~SettingsWindow() { if (window_) DestroyWindow(window_); }

bool SettingsWindow::show(HINSTANCE instance, HWND controller, Preferences& prefs) {
    if (window_) {
        ShowWindow(window_, SW_RESTORE);
        SetForegroundWindow(window_);
        return true;
    }
    controller_ = controller;
    prefs_ = &prefs;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = windowClass;
    wc.lpfnWndProc = wndproc;
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
    if (!InitCommonControlsEx(&controls) ||
        (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)) return false;
    const UINT dpi = GetDpiForSystem();
    CreateWindowExW(0, windowClass, L"FW3 Wallpaper", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, ui::scale(960, dpi), ui::scale(600, dpi), nullptr, nullptr, instance, this);
    if (window_) ShowWindow(window_, SW_SHOW);
    return window_ != nullptr;
}

void SettingsWindow::refresh() {
    if (!window_) return;
    const bool active = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::active), 0) != 0;
    SetWindowTextW(applyButton_, active ? L"배경 중지" : L"배경 적용");
    InvalidateRect(window_, nullptr, FALSE);
}

void SettingsWindow::refresh_monitors() {
    if (!window_ || !monitorList_) return;
    monitors_ = desktop_monitors();
    SendMessageW(monitorList_, CB_RESETCONTENT, 0, 0);
    unsigned selected = 0;
    for (unsigned i = 0; i < monitors_.size(); ++i) {
        const auto label = std::to_wstring(i + 1) + L"  " + monitors_[i].label;
        SendMessageW(monitorList_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
        if (monitors_[i].id == prefs_->monitorId) selected = i;
    }
    SendMessageW(monitorList_, CB_SETCURSEL, selected, 0);
}

void SettingsWindow::update_duration() {
    const auto value = SendMessageW(duration_, TBM_GETPOS, 0, 0);
    const auto text = L"전환 시간  ·  " + std::to_wstring(value) + L" ms";
    SetWindowTextW(durationLabel_, text.c_str());
}

void SettingsWindow::refresh_clock_options() {
    if (!window_ || !duration_) return;
    for (unsigned i = 0; i < switches_.size(); ++i) {
        const bool enabled = (prefs_->clock.flags & switchFlags[i]) != 0;
        SendMessageW(switches_[i], BM_SETCHECK, (i == 3 ? !enabled : enabled) ? BST_CHECKED : BST_UNCHECKED, 0);
    }
    if (SendMessageW(duration_, TBM_GETPOS, 0, 0) != prefs_->clock.flipMs)
        SendMessageW(duration_, TBM_SETPOS, TRUE, prefs_->clock.flipMs);
    SendMessageW(frameRateList_, CB_SETCURSEL, frame_rate_code(prefs_->clock.frameRate) - 1, 0);
    update_duration();
    InvalidateRect(window_, nullptr, FALSE);
}

void SettingsWindow::prepare_theme() {
    if (!ui_.update_resources(GetDpiForWindow(window_), prefs_->theme)) return;
    ui_.apply_window_theme(window_);
    for (const auto child : {settingsButton_, applyButton_, duration_, durationLabel_, frameRateList_, frameRateLabel_,
                             monitorList_, monitorLabel_}) {
        ui_.set_font(child);
        ui_.apply_window_theme(child);
    }
    for (const auto child : switches_) ui_.set_font(child);
    ui_.release_previous_fonts();
    layout();
    InvalidateRect(window_, nullptr, FALSE);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void SettingsWindow::layout() {
    if (!settingsButton_ || !applyButton_ || !duration_ || !durationLabel_ || !frameRateList_ || !frameRateLabel_ ||
        !monitorList_ || !monitorLabel_) return;
    RECT client{};
    GetClientRect(window_, &client);
    const int right = ui_.dip(client.right);
    const int pane = right - std::clamp(right * 27 / 100, 208, 320);
    constexpr int row = ui::metrics::toolbarRow;
    constexpr int button = ui::metrics::toolbarButton;
    const int margin = ui::space::lg;
    ui::place(settingsButton_, ui_.rect(right - button - ui::space::sm, (row - button) / 2,
                                        right - ui::space::sm, (row + button) / 2));
    for (unsigned i = 0; i < switches_.size(); ++i) {
        const int y = row + 55 + static_cast<int>(i) * ui::metrics::navigationRow;
        ui::place(switches_[i], ui_.rect(pane + margin, y, right - margin, y + ui::metrics::toolbarButton));
    }
    ui::place(durationLabel_, ui_.rect(pane + margin, row + 193, right - margin, row + 213));
    ui::place(duration_, ui_.rect(pane + margin, row + 216, right - margin, row + 244));
    ui::place(frameRateLabel_, ui_.rect(pane + margin, row + 253, right - margin, row + 275));
    ui::place(frameRateList_, ui_.rect(pane + margin, row + 279, right - margin, row + 400));
    ui::place(monitorLabel_, ui_.rect(pane + margin, row + 321, right - margin, row + 343));
    ui::place(monitorList_, ui_.rect(pane + margin, row + 347, right - margin, row + 447));
    ui::place(applyButton_, ui_.rect(pane + margin, row + 396, right - margin, row + 396 + ui::metrics::dialogActionHeight));
}

void SettingsWindow::paint() {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(window_, &ps);
    RECT client{};
    GetClientRect(window_, &client);
    const auto& c = ui_.colors();
    const int right = ui_.dip(client.right), bottom = ui_.dip(client.bottom);
    const int pane = right - std::clamp(right * 27 / 100, 208, 320);
    constexpr int row = ui::metrics::toolbarRow;
    ui::fill(dc, client, c.canvas);
    ui::fill(dc, ui_.rect(pane, row, right, bottom), c.surface);
    ui::fill(dc, ui_.rect(pane - 1, row, pane, bottom), c.line);
    ui::paint_toolbar(dc, ui_.rect(0, 0, right, row), ui_, {});

    const int cardRight = std::min(258, pane - ui::space::xl);
    const RECT image = ui_.rect(ui::space::xl, row + ui::space::xl, cardRight, row + 148);
    paint_clock_preview(dc, image, prefs_->clock);
    ui::frame(dc, image, c.accent, 1);
    ui_.text(dc, ui_.rect(ui::space::xl, row + 152, cardRight, row + 182), L"플립 시계",
        ui::Type::strong, c.text);
    ui_.text(dc, ui_.rect(pane + ui::space::lg, row + 16, right - ui::space::lg, row + 47), L"플립 시계",
        ui::Type::title, c.text);
    EndPaint(window_, &ps);
}

void SettingsWindow::report_error(const wchar_t* text) const {
    MessageBoxW(window_, text, L"FW3 Wallpaper", MB_OK | MB_ICONERROR);
}

LRESULT SettingsWindow::message(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_CREATE: {
        const auto instance = reinterpret_cast<CREATESTRUCTW*>(lp)->hInstance;
        settingsButton_ = CreateWindowW(L"BUTTON", L"설정", WS_CHILD | WS_VISIBLE | WS_TABSTOP, 0, 0, 0, 0,
            window_, reinterpret_cast<HMENU>(settingsId), instance, nullptr);
        applyButton_ = CreateWindowW(L"BUTTON", L"배경 적용", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW, 0, 0, 0, 0,
            window_, reinterpret_cast<HMENU>(applyId), instance, nullptr);
        for (unsigned i = 0; i < switches_.size(); ++i) {
            switches_[i] = CreateWindowW(L"BUTTON", switchNames[i], WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_AUTOCHECKBOX,
                0, 0, 0, 0, window_, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(firstSwitchId + i)), instance, nullptr);
            if (!switches_[i] || !ui::style_tool_button(switches_[i], ui_, ui::ToolIcon::none, ui::ToolLabel::toggle, true)) return -1;
        }
        durationLabel_ = CreateWindowW(L"STATIC", L"전환 시간", WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0,
            window_, nullptr, instance, nullptr);
        duration_ = CreateWindowW(TRACKBAR_CLASSW, L"전환 시간", WS_CHILD | WS_VISIBLE | WS_TABSTOP | TBS_NOTICKS,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(durationId), instance, nullptr);
        frameRateLabel_ = CreateWindowW(L"STATIC", L"전환 프레임", WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0,
            window_, nullptr, instance, nullptr);
        frameRateList_ = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(frameRateId), instance, nullptr);
        monitorLabel_ = CreateWindowW(L"STATIC", L"출력 모니터", WS_CHILD | WS_VISIBLE | SS_LEFT, 0, 0, 0, 0,
            window_, nullptr, instance, nullptr);
        monitorList_ = CreateWindowW(L"COMBOBOX", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(monitorId), instance, nullptr);
        if (!settingsButton_ || !applyButton_ || !duration_ || !durationLabel_ || !frameRateList_ || !frameRateLabel_ ||
            !monitorList_ || !monitorLabel_) return -1;
        SendMessageW(duration_, TBM_SETRANGE, FALSE, MAKELONG(minimumFlipMs, maximumFlipMs));
        SendMessageW(duration_, TBM_SETLINESIZE, 0, 50);
        SendMessageW(duration_, TBM_SETPAGESIZE, 0, 200);
        ui::add_tooltip(duration_, L"숫자판 전환 시간 (100–2000 ms)");
        for (const auto fps : frameRates) {
            const auto label = std::to_wstring(fps) + L" FPS";
            if (SendMessageW(frameRateList_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str())) < 0) return -1;
        }
        ui::add_tooltip(frameRateList_, L"분이 바뀔 때 재생하는 플립 애니메이션의 최대 프레임");
        refresh_clock_options();
        refresh_monitors();
        prepare_theme();
        if (!ui::style_tool_button(settingsButton_, ui_, ui::ToolIcon::settings, ui::ToolLabel::iconOnly) ||
            !ui::style_button(applyButton_, ui::Button::primary)) return -1;
        ui::add_tooltip(settingsButton_, L"설정");
        refresh();
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == settingsId && HIWORD(wp) == BN_CLICKED) {
            HMENU menu = CreatePopupMenu();
            if (!menu) return 0;
            AppendMenuW(menu, MF_STRING | (prefs_->theme == ui::Theme::light ? MF_CHECKED : 0), lightId, L"밝은 테마");
            AppendMenuW(menu, MF_STRING | (prefs_->theme == ui::Theme::dark ? MF_CHECKED : 0), darkId, L"어두운 테마");
            RECT area{};
            GetWindowRect(settingsButton_, &area);
            const UINT pick = static_cast<UINT>(TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTALIGN,
                area.right, area.bottom, 0, window_, nullptr));
            DestroyMenu(menu);
            if (pick == lightId || pick == darkId) {
                prefs_->theme = pick == darkId ? ui::Theme::dark : ui::Theme::light;
                if (!prefs_->save()) report_error(L"설정을 저장하지 못했습니다.");
                prepare_theme();
            }
        } else if (LOWORD(wp) == applyId && HIWORD(wp) == BN_CLICKED) {
            const auto active = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::active), 0);
            const auto hr = static_cast<HRESULT>(SendMessageW(controller_, controlMessage,
                static_cast<WPARAM>(active ? Command::stop : Command::start), 0));
            if (FAILED(hr)) report_error(L"Windows 바탕화면에 플립 시계를 연결하지 못했습니다.");
        } else if (LOWORD(wp) >= firstSwitchId && LOWORD(wp) < firstSwitchId + switches_.size() && HIWORD(wp) == BN_CLICKED) {
            const unsigned i = LOWORD(wp) - firstSwitchId;
            const unsigned flag = switchFlags[i];
            const bool checked = SendMessageW(switches_[i], BM_GETCHECK, 0, 0) == BST_CHECKED;
            const auto result = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::setClockOptions),
                (flag << 8) | ((i == 3 ? !checked : checked) ? flag : 0));
            if (FAILED(static_cast<HRESULT>(result))) report_error(L"설정을 저장하지 못했습니다.");
        } else if (LOWORD(wp) == frameRateId && HIWORD(wp) == CBN_SELCHANGE) {
            const auto index = SendMessageW(frameRateList_, CB_GETCURSEL, 0, 0);
            if (index < 0 || static_cast<size_t>(index) >= frameRates.size()) return 0;
            const auto result = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::setClockOptions),
                (index + 1) << frameRateShift);
            if (FAILED(static_cast<HRESULT>(result))) report_error(L"설정을 저장하지 못했습니다.");
        } else if (LOWORD(wp) == monitorId && HIWORD(wp) == CBN_SELCHANGE) {
            const auto index = SendMessageW(monitorList_, CB_GETCURSEL, 0, 0);
            if (index < 0 || static_cast<size_t>(index) >= monitors_.size()) return 0;
            if (SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::active), 0)) {
                const auto result = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::start), index + 1);
                if (FAILED(static_cast<HRESULT>(result))) report_error(L"선택한 모니터에 배경을 적용하지 못했습니다.");
            } else {
                prefs_->monitorId = monitors_[index].id;
                if (!prefs_->save()) report_error(L"설정을 저장하지 못했습니다.");
            }
        }
        return 0;
    case WM_HSCROLL:
        if (reinterpret_cast<HWND>(lp) != duration_) break;
        update_duration();
        if (LOWORD(wp) != TB_THUMBTRACK) {
            const auto value = SendMessageW(duration_, TBM_GETPOS, 0, 0);
            const auto result = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::setClockOptions), value << 16);
            if (FAILED(static_cast<HRESULT>(result))) report_error(L"설정을 저장하지 못했습니다.");
        }
        return 0;
    case WM_SIZE: layout(); InvalidateRect(window_, nullptr, FALSE); return 0;
    case WM_GETMINMAXINFO: {
        auto* bounds = reinterpret_cast<MINMAXINFO*>(lp);
        const UINT dpi = GetDpiForWindow(window_);
        bounds->ptMinTrackSize = {ui::scale(560, dpi), ui::scale(500, dpi)};
        return 0;
    }
    case WM_DPICHANGED:
        ui::apply_dpi_rect(window_, *reinterpret_cast<const RECT*>(lp));
        prepare_theme();
        return 0;
    case WM_SETTINGCHANGE: prepare_theme(); return 0;
    case WM_DRAWITEM:
        if (ui::draw_button(ui_, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp))) return TRUE;
        break;
    case WM_CTLCOLORSTATIC:
        SetTextColor(reinterpret_cast<HDC>(wp), ui_.colors().text);
        SetBkColor(reinterpret_cast<HDC>(wp), ui_.colors().surface);
        return reinterpret_cast<LRESULT>(ui_.surface_brush());
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_CLOSE:
        DestroyWindow(window_);
        if (!SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::active), 0))
            PostMessageW(controller_, WM_CLOSE, 0, 0);
        return 0;
    }
    return DefWindowProcW(window_, msg, wp, lp);
}

LRESULT CALLBACK SettingsWindow::wndproc(HWND window, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<SettingsWindow*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = static_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        self->window_ = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    if (!self) return DefWindowProcW(window, msg, wp, lp);
    const auto result = self->message(msg, wp, lp);
    if (msg == WM_NCDESTROY) self->window_ = nullptr;
    return result;
}
