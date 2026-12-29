#include "settings.hpp"
#include "clock_art.hpp"
#include "desktop.hpp"
#include "widget_art.hpp"

#include <shellapi.h>
#include "preferences_file.hpp"
#include <algorithm>
#include <filesystem>

namespace ui = fw3::ui;
namespace {
constexpr WORD settingsId = 101, applyId = 102, fullscreenId = 103, monitorId = 104;
constexpr WORD firstSwitchId = 110, durationId = 114;
constexpr WORD frameRateId = 115;
constexpr WORD layoutModeId = 120, firstSlotId = 121, cityEditId = 125, citySaveId = 126, creditId = 127;
constexpr UINT lightId = 201, darkId = 202;
constexpr unsigned switchFlags[]{showYear, showMonthDay, showWeekday, use12Hour};
constexpr const wchar_t* switchNames[]{L"연도 표시", L"월일 표시", L"요일 표시", L"24시간 표시"};
constexpr const wchar_t* slotNames[]{L"왼쪽 위", L"오른쪽 위", L"왼쪽 아래", L"오른쪽 아래"};
constexpr int pane_width(int width) { return std::clamp(width * 27 / 100, 232, 320); }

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
    widgets = read_widget_layout(path);
    wchar_t city[maxWeatherCity + 2]{};
    GetPrivateProfileStringW(L"Widgets", L"WeatherCity", L"", city, ARRAYSIZE(city), path.c_str());
    if (valid_weather_city(city)) weatherCity = city;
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
        L"\r\nMonitor=" + monitorId + L"\r\n[Widgets]\r\nLayout=" + std::to_wstring(widgets.packed()) +
        L"\r\nWeatherCity=" + weatherCity + L"\r\n";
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

bool SettingsWindow::show(HINSTANCE instance, HWND controller, Preferences& prefs, const WidgetData& widgetData) {
    if (window_) {
        ShowWindow(window_, SW_RESTORE);
        SetForegroundWindow(window_);
        return true;
    }
    controller_ = controller;
    prefs_ = &prefs;
    widgetData_ = &widgetData;
    WNDCLASSW wc{};
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = settingsWindowClass;
    wc.lpfnWndProc = wndproc;
    const INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
    if (!InitCommonControlsEx(&controls) ||
        (!RegisterClassW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS)) return false;
    const UINT dpi = GetDpiForSystem();
    CreateWindowExW(0, settingsWindowClass, L"FW3 Wallpaper", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT, ui::scale(960, dpi), ui::scale(620, dpi), nullptr, nullptr, instance, this);
    if (window_) ui::show_window(window_, L"FW3 Wallpaper");
    return window_ != nullptr;
}

void SettingsWindow::refresh() {
    if (!window_) return;
    const bool active = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::active), 0) != 0;
    const bool fullscreen = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::fullscreenActive), 0) != 0;
    SetWindowTextW(applyButton_, active && !fullscreen ? L"배경 중지" : L"배경 적용");
    SetWindowTextW(fullscreenButton_, fullscreen ? L"전체 화면 종료" : L"전체 화면");
    EnableWindow(applyButton_, !fullscreen);
    EnableWindow(monitorList_, !fullscreen);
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
    layout();
    InvalidateRect(window_, nullptr, FALSE);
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

void SettingsWindow::refresh_widgets() {
    if (!layoutMode_) return;
    SendMessageW(layoutMode_, CB_SETCURSEL, prefs_->widgets.grid ? 1 + static_cast<unsigned>(prefs_->widgets.focus) : 0, 0);
    for (unsigned i = 0; i < slotLists_.size(); ++i) {
        SendMessageW(slotLists_[i], CB_SETCURSEL, static_cast<WPARAM>(prefs_->widgets.slots[i]), 0);
        EnableWindow(slotLists_[i], prefs_->widgets.grid && prefs_->widgets.focus == Widget::empty);
    }
    refresh_widget_preview();
}

void SettingsWindow::refresh_weather_city() {
    if (cityEdit_) SetWindowTextW(cityEdit_, prefs_->weatherCity.c_str());
    refresh_widget_preview();
}

void SettingsWindow::refresh_widget_preview(unsigned changes) {
    if (!window_) return;
    if (changes == ~0u || !prefs_->widgets.grid) {
        InvalidateRect(window_, &preview_, FALSE);
        return;
    }
    for (unsigned i = 0; i < prefs_->widgets.visible_count(); ++i) {
        if (!(changes & widget_bit(prefs_->widgets.visible_widget(i)))) continue;
        const RECT tile = widget_tile(preview_, i, prefs_->widgets.focus != Widget::empty);
        InvalidateRect(window_, &tile, FALSE);
    }
}

bool SettingsWindow::create_widget_options(HINSTANCE instance) {
    const auto create = [&](const wchar_t* cls, const wchar_t* title, DWORD style, WORD id = 0, DWORD exStyle = 0) {
        return CreateWindowExW(exStyle, cls, title, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, window_,
            reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance, nullptr);
    };
    constexpr DWORD listStyle = WS_TABSTOP | CBS_DROPDOWNLIST;
    profilesButton_ = create(L"BUTTON", L"저장한 배치", WS_TABSTOP | BS_OWNERDRAW, 128);
    if (!profilesButton_ || !ui::style_button(profilesButton_, ui::Button::secondary)) return false;
    layoutLabel_ = create(L"STATIC", L"화면 배치", SS_LEFT);
    layoutMode_ = create(L"COMBOBOX", L"화면 배치", listStyle, layoutModeId);
    cityLabel_ = create(L"STATIC", L"날씨 도시", SS_LEFT);
    cityEdit_ = create(L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, cityEditId, WS_EX_CLIENTEDGE);
    citySave_ = create(L"BUTTON", L"저장", WS_TABSTOP | BS_OWNERDRAW, citySaveId);
    weatherCreditLabel_ = create(L"STATIC", L"날씨 데이터", SS_LEFT);
    weatherCredit_ = create(L"BUTTON", L"Open-Meteo · CC BY 4.0", WS_TABSTOP | BS_OWNERDRAW, creditId);
    if (!layoutLabel_ || !layoutMode_ || !cityLabel_ || !cityEdit_ || !citySave_ || !weatherCreditLabel_ ||
        !weatherCredit_ || !ui::style_button(citySave_, ui::Button::secondary) ||
        !ui::style_button(weatherCredit_, ui::Button::secondary)) return false;
    for (const auto* option : {L"클래식 시계", L"4분할 위젯"})
        if (SendMessageW(layoutMode_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(option)) < 0) return false;
    for (size_t i = 1; i < widgetLabels.size(); ++i) {
        const auto option = std::wstring(widgetLabels[i]) + L" 크게";
        if (SendMessageW(layoutMode_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(option.c_str())) < 0) return false;
    }
    for (unsigned i = 0; i < slotLists_.size(); ++i) {
        slotLabels_[i] = create(L"STATIC", slotNames[i], SS_LEFT);
        slotLists_[i] = create(L"COMBOBOX", slotNames[i], listStyle, static_cast<WORD>(firstSlotId + i));
        if (!slotLabels_[i] || !slotLists_[i]) return false;
        for (const auto* label : widgetLabels)
            if (SendMessageW(slotLists_[i], CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label)) < 0) return false;
    }
    SendMessageW(cityEdit_, EM_SETLIMITTEXT, maxWeatherCity, 0);
    SendMessageW(cityEdit_, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"예: 서울 또는 Bangkok, Thailand"));
    ui::add_tooltip(citySave_, L"날씨 위젯의 현재 날씨와 7일 예보에 사용할 도시를 저장합니다.");
    ui::add_tooltip(weatherCredit_, L"날씨 데이터 출처와 라이선스를 엽니다.");
    refresh_widgets();
    refresh_weather_city();
    return true;
}

void SettingsWindow::prepare_theme() {
    if (!ui_.update_resources(GetDpiForWindow(window_), prefs_->theme)) return;
    ui_.apply_window_theme(window_);
    for (const auto child : {settingsButton_, applyButton_, fullscreenButton_, duration_, durationLabel_, frameRateList_, frameRateLabel_,
                             monitorList_, monitorLabel_, profilesButton_, layoutLabel_, layoutMode_, cityLabel_, cityEdit_, citySave_,
                             weatherCredit_, weatherCreditLabel_}) {
        ui_.set_font(child);
        ui_.apply_window_theme(child);
    }
    for (const auto combo : {layoutMode_, frameRateList_, monitorList_}) ui::style_dialog_combo(combo, ui_);
    ui::style_dialog_field(cityEdit_, ui_);
    for (const auto child : switches_) ui_.set_font(child);
    for (unsigned i = 0; i < slotLists_.size(); ++i) {
        ui_.set_font(slotLabels_[i]);
        ui_.set_font(slotLists_[i]);
        ui_.apply_window_theme(slotLists_[i]);
        ui::style_dialog_combo(slotLists_[i], ui_);
    }
    ui_.release_previous_fonts();
    layout();
    InvalidateRect(window_, nullptr, FALSE);
    RedrawWindow(window_, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void SettingsWindow::layout() {
    if (!settingsButton_ || !applyButton_ || !fullscreenButton_ || !duration_ || !durationLabel_ || !frameRateList_ || !frameRateLabel_ ||
        !monitorList_ || !monitorLabel_) return;
    RECT client{};
    GetClientRect(window_, &client);
    const int right = ui_.dip(client.right);
    const int pane = right - pane_width(right);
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
    constexpr int actionTop = row + 388;
    constexpr int actionBottom = actionTop + ui::metrics::dialogActionHeight;
    const int middle = (pane + right) / 2;
    ui::place(applyButton_, ui_.rect(pane + margin, actionTop, middle - ui::space::xs, actionBottom));
    ui::place(fullscreenButton_, ui_.rect(middle + ui::space::xs, actionTop, right - margin, actionBottom));
    if (!layoutMode_) return;
    const int left = ui::space::xl, end = pane - ui::space::xl, column = (left + end) / 2;
    ui::place(layoutLabel_, ui_.rect(left, row + 23, left + 102, row + 49));
    ui::place(layoutMode_, ui_.rect(left + 110, row + 17, left + 279, row + 310));
    ui::place(profilesButton_, ui_.rect(left + 287, row + 17, left + 389, row + 45));
    const int previewTop = row + 63;
    const int availableHeight = std::max(90, ui_.dip(client.bottom) - previewTop - 225);
    const auto selected = SendMessageW(monitorList_, CB_GETCURSEL, 0, 0);
    int monitorWidth = 16, monitorHeight = 9;
    if (selected >= 0 && static_cast<size_t>(selected) < monitors_.size()) {
        const auto bounds = monitors_[selected].bounds;
        monitorWidth = std::max(1L, bounds.right - bounds.left);
        monitorHeight = std::max(1L, bounds.bottom - bounds.top);
    }
    const int width = std::min(end - left, MulDiv(availableHeight, monitorWidth, monitorHeight));
    const int height = MulDiv(width, monitorHeight, monitorWidth);
    const int previewLeft = (left + end - width) / 2;
    preview_ = ui_.rect(previewLeft, previewTop, previewLeft + width, previewTop + height);
    const int controlsTop = previewTop + height + 15;
    for (unsigned i = 0; i < slotLists_.size(); ++i) {
        const int x = (i & 1) ? column + ui::space::sm : left;
        const int rightEdge = (i & 1) ? end : column - ui::space::sm;
        const int y = controlsTop + ((i & 2) ? 65 : 0);
        ui::place(slotLabels_[i], ui_.rect(x, y, rightEdge, y + 23));
        ui::place(slotLists_[i], ui_.rect(x, y + 23, rightEdge, y + 157));
    }
    ui::place(cityLabel_, ui_.rect(left, controlsTop + 137, left + 91, controlsTop + 162));
    ui::place(cityEdit_, ui_.rect(left + 94, controlsTop + 132, end - 73, controlsTop + 160));
    ui::place(citySave_, ui_.rect(end - 63, controlsTop + 132, end, controlsTop + 160));
    ui::place(weatherCreditLabel_, ui_.rect(left, controlsTop + 177, left + 92, controlsTop + 198));
    ui::place(weatherCredit_, ui_.rect(left + 94, controlsTop + 172, left + 260, controlsTop + 200));
}

void SettingsWindow::paint() {
    PAINTSTRUCT ps{};
    HDC dc = BeginPaint(window_, &ps);
    RECT client{};
    GetClientRect(window_, &client);
    const auto& c = ui_.colors();
    const int right = ui_.dip(client.right), bottom = ui_.dip(client.bottom);
    const int pane = right - pane_width(right);
    constexpr int row = ui::metrics::toolbarRow;
    ui::fill(dc, client, c.canvas);
    ui::fill(dc, ui_.rect(pane, row, right, bottom), c.surface);
    ui::fill(dc, ui_.rect(pane - 1, row, pane, bottom), c.line);
    ui::paint_toolbar(dc, ui_.rect(0, 0, right, row), ui_, {});

    RECT dirty{};
    if (IntersectRect(&dirty, &ps.rcPaint, &preview_)) {
        if (prefs_->widgets.grid && clock_art_ready()) {
            const int width = preview_.right - preview_.left, height = preview_.bottom - preview_.top;
            SYSTEMTIME today{};
            GetLocalTime(&today);
            WidgetData sample = *widgetData_;
            if (sample.weather.status == WeatherStatus::unset && !prefs_->weatherCity.empty()) {
                sample.weather.status = WeatherStatus::loading;
            }
            {
                Gdiplus::Graphics graphics(dc);
                graphics.TranslateTransform(static_cast<float>(preview_.left), static_cast<float>(preview_.top));
                unsigned visible = 0;
                for (unsigned i = 0; i < prefs_->widgets.visible_count(); ++i) {
                    const RECT tile = widget_tile(preview_, i, prefs_->widgets.focus != Widget::empty);
                    if (RectVisible(dc, &tile)) visible |= 1u << i;
                }
                paint_widget_board(graphics, width, height, prefs_->widgets, sample,
                    {today.wYear, today.wMonth, today.wDay, today.wDayOfWeek}, today.wHour * 60u + today.wMinute, prefs_->clock.flags, visible);
                for (unsigned i = 0; i < prefs_->widgets.visible_count(); ++i) {
                    if (!(visible & (1u << i)) || prefs_->widgets.visible_widget(i) != Widget::clock) continue;
                    const auto card = widget_card(i, static_cast<float>(width), static_cast<float>(height), prefs_->widgets.focus != Widget::empty);
                    paint_widget_clock_preview(graphics, widget_clock_area(card, prefs_->clock.flags), today.wHour,
                        today.wMinute, prefs_->clock.flags);
                }
            }
        } else {
            paint_clock_preview(dc, preview_, prefs_->clock);
        }
        ui::frame(dc, preview_, c.line, 1);
    }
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
        fullscreenButton_ = CreateWindowW(L"BUTTON", L"전체 화면", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
            0, 0, 0, 0, window_, reinterpret_cast<HMENU>(fullscreenId), instance, nullptr);
        if (!settingsButton_ || !applyButton_ || !fullscreenButton_ || !duration_ || !durationLabel_ || !frameRateList_ || !frameRateLabel_ ||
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
        if (!create_widget_options(instance)) return -1;
        refresh_clock_options();
        refresh_monitors();
        prepare_theme();
        if (!ui::style_tool_button(settingsButton_, ui_, ui::ToolIcon::settings, ui::ToolLabel::iconOnly) ||
            !ui::style_button(applyButton_, ui::Button::primary) ||
            !ui::style_button(fullscreenButton_, ui::Button::secondary)) return -1;
        ui::add_tooltip(settingsButton_, L"설정");
        ui::add_tooltip(fullscreenButton_, L"선택한 모니터에 현재 화면 배치를 표시합니다. Esc로 종료합니다.");
        refresh();
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == 128 && HIWORD(wp) == BN_CLICKED) {
            manage_profiles(window_, controller_, prefs_->theme);
            return 0;
        }
        if (LOWORD(wp) == settingsId && HIWORD(wp) == BN_CLICKED) {
            HMENU menu = CreatePopupMenu();
            if (!menu) return 0;
            AppendMenuW(menu, MF_STRING | (prefs_->theme == ui::Theme::light ? MF_CHECKED : 0), lightId, L"밝은 테마");
            AppendMenuW(menu, MF_STRING | (prefs_->theme == ui::Theme::dark ? MF_CHECKED : 0), darkId, L"어두운 테마");
            RECT area{};
            GetWindowRect(settingsButton_, &area);
            const UINT pick = ui::track_popup_menu(ui_,menu,TPM_RIGHTALIGN,area.right,area.bottom,window_);
            DestroyMenu(menu);
            if (pick == lightId || pick == darkId) {
                prefs_->theme = pick == darkId ? ui::Theme::dark : ui::Theme::light;
                if (!prefs_->save()) report_error(L"설정을 저장하지 못했습니다.");
                prepare_theme();
            }
        } else if (LOWORD(wp) == layoutModeId && HIWORD(wp) == CBN_SELCHANGE) {
            auto layout = prefs_->widgets;
            const auto index = SendMessageW(layoutMode_, CB_GETCURSEL, 0, 0);
            if (index == CB_ERR) break;
            layout.grid = index != 0;
            layout.focus = index > 1 ? static_cast<Widget>(index - 1) : Widget::empty;
            if (FAILED(static_cast<HRESULT>(SendMessageW(controller_, controlMessage,
                    static_cast<WPARAM>(Command::setWidgetLayout), layout.packed()))))
                report_error(L"화면 배치를 저장하지 못했습니다.");
        } else if (LOWORD(wp) >= firstSlotId && LOWORD(wp) < firstSlotId + slotLists_.size() && HIWORD(wp) == CBN_SELCHANGE) {
            const auto slot = LOWORD(wp) - firstSlotId;
            const auto selected = SendMessageW(slotLists_[slot], CB_GETCURSEL, 0, 0);
            if (selected < 0 || static_cast<size_t>(selected) >= widgetNames.size()) return 0;
            auto layout = prefs_->widgets;
            layout.slots[slot] = static_cast<Widget>(selected);
            if (FAILED(static_cast<HRESULT>(SendMessageW(controller_, controlMessage,
                    static_cast<WPARAM>(Command::setWidgetLayout), layout.packed()))))
                report_error(L"위젯 배치를 저장하지 못했습니다.");
        } else if (LOWORD(wp) == citySaveId && HIWORD(wp) == BN_CLICKED) {
            wchar_t city[maxWeatherCity + 1]{};
            const int length = GetWindowTextW(cityEdit_, city, ARRAYSIZE(city));
            COPYDATASTRUCT data{weatherCityCopyData, static_cast<DWORD>((length + 1) * sizeof(wchar_t)), city};
            if (!SendMessageW(controller_, WM_COPYDATA, reinterpret_cast<WPARAM>(window_), reinterpret_cast<LPARAM>(&data)))
                report_error(L"도시 이름을 두 글자 이상 입력하거나 비워 주세요.");
        } else if (LOWORD(wp) == creditId && HIWORD(wp) == BN_CLICKED) {
            ShellExecuteW(window_, L"open", L"https://open-meteo.com/en/terms", nullptr, nullptr, SW_SHOWNORMAL);
        } else if (LOWORD(wp) == applyId && HIWORD(wp) == BN_CLICKED) {
            const auto active = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::active), 0);
            const auto hr = static_cast<HRESULT>(SendMessageW(controller_, controlMessage,
                static_cast<WPARAM>(active ? Command::stop : Command::start), 0));
            if (FAILED(hr)) report_error(L"Windows 바탕화면에 플립 시계를 연결하지 못했습니다.");
        } else if (LOWORD(wp) == fullscreenId && HIWORD(wp) == BN_CLICKED) {
            const bool fullscreen = SendMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::fullscreenActive), 0) != 0;
            const auto hr = static_cast<HRESULT>(SendMessageW(controller_, controlMessage,
                static_cast<WPARAM>(fullscreen ? Command::exitFullscreen : Command::fullscreen), 0));
            if (FAILED(hr)) report_error(L"플립 시계를 전체 화면으로 열지 못했습니다.");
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
                layout();
                InvalidateRect(window_, nullptr, FALSE);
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
        bounds->ptMinTrackSize = {ui::scale(720, dpi), ui::scale(590, dpi)};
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
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        const auto dc = reinterpret_cast<HDC>(wp);
        const auto child = reinterpret_cast<HWND>(lp);
        const bool canvas = child == layoutLabel_ || child == cityLabel_ || child == weatherCreditLabel_ ||
            std::find(slotLabels_.begin(), slotLabels_.end(), child) != slotLabels_.end();
        const auto bg = canvas ? ui_.colors().canvas : ui_.colors().surface;
        SetTextColor(dc, ui_.colors().text);
        SetBkColor(dc, bg);
        SetDCBrushColor(dc, bg);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    }
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_CLOSE:
        DestroyWindow(window_);
        PostMessageW(controller_, controlMessage, static_cast<WPARAM>(Command::exitIfIdle), 0);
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
    if (msg == WM_NCDESTROY) {
        self->window_ = nullptr;
        self->layoutMode_ = nullptr;
        self->cityEdit_ = nullptr;
    }
    return result;
}
