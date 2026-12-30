#include "cloudflare_dns.hpp"
#include "block_history.hpp"
#include "activity.hpp"
#include "ai_detection.hpp"
#include "app_ports.hpp"
#include "filter_feed.hpp"
#include "filter_policy.hpp"
#include "gui_messages.hpp"
#include "host_name.hpp"
#include "inspection_identity.hpp"
#include "kakao_banner.hpp"
#include "preferences.hpp"
#include "proxy_journal.hpp"
#include "startup.hpp"
#include "Fw3Ui.hpp"
#include "Fw3DocumentUi.hpp"
#include <shellapi.h>
#include <commdlg.h>
#include <windowsx.h>

#include <array>
#include <functional>
#include <memory>
#include <stdexcept>
#include <thread>
#include <tuple>

namespace {
namespace guard = fw3::guard;
namespace ui = fw3::ui;

constexpr wchar_t optionsClass[] = L"FW3Guard.Options";
constexpr wchar_t dashboardPlacement[] = L"FW3 Guard";
constexpr wchar_t optionsPlacement[] = L"FW3 Guard\\Options";
constexpr UINT completed = WM_APP + 1;
constexpr UINT trayEvent = WM_APP + 4;
constexpr UINT portsCompleted = WM_APP + 5;
constexpr UINT historyCompleted = WM_APP + 6;
constexpr UINT learningCompleted = WM_APP + 9;
constexpr UINT dnsTestCompleted = WM_APP + 7;
constexpr UINT_PTR watchTimer = 42;
constexpr UINT_PTR trayRetryTimer = 43;
constexpr UINT_PTR requestLogTimer = 44;
enum Id {
    toggle = 101, refresh, options, openLists, openDns, toggleDpi,
    navProtection = 201, navLists, navThreats, navDns, navTheme, navHistory, navPorts, navAllowlist, navStartup, navAppInspection,
    navRequestExceptions, navRequestLog, navAI,
    toggleAI=250, trainAI, refreshAI=254, webExtension=257,
    addEntry = 220, removeEntry, selectEntry, testEntry, resetEntries, updateLists, filterCatalog, detectorGuard, toggleAllowlist,
    toggleAutomaticProtection, toggleWindowsStartup, toggleDomainInspection, browseInspectionApp,
    addAppInspectionException, removeAppInspectionException, addRequestException, removeRequestException, addLogException,
    toggleKakaoBanner,
    saveProtection = 240, createCertificate, trustCertificate, removeCertificate,
    themeSystem = 260, themeLight, themeDark, inspectionMode = 299,
    trayOpen = 401, trayToggle, trayOptions, trayExit, trayHistory,
    addException = 430, removeException, showExceptions, refreshHistory, togglePort, refreshPorts,
    addDomainException, domainExceptionInput, cancelExceptionEdit, appInspectionFromHistory, searchHistorySite, toggleCompatibility, toggleAcceleration, clearFilteredCache, choosePolicy, savePolicy,
    portList = 318, sectionBase = 500, tabBase = 510, exceptionMenu = 520, toggleYouTubeAds, toggleHideShorts, toggleActivity, toggleNotices, toggleTelemetry
};
enum class Page { protection, filters, threats, dns, appearance, history, ports, allowlist, startup, appInspection, requestExceptions, requestLog, ai, sites, youtube, apps };
struct Section {
    const wchar_t* title;
    ui::ToolIcon icon;
    int count;
    std::array<Page, 4> pages;
};
constexpr std::array sections{
    Section{L"보호 설정", ui::ToolIcon::shield, 3, {Page::protection, Page::filters, Page::threats}},
    Section{L"예외 관리", ui::ToolIcon::files, 4, {Page::sites, Page::allowlist, Page::appInspection, Page::requestExceptions}},
    Section{L"활동 기록", ui::ToolIcon::history, 2, {Page::history, Page::requestLog}},
    Section{L"네트워크", ui::ToolIcon::network, 3, {Page::dns, Page::ports, Page::apps}},
    Section{L"YouTube", ui::ToolIcon::play, 1, {Page::youtube}},
    Section{L"AI 광고 탐지", ui::ToolIcon::filter, 1, {Page::ai}},
    Section{L"일반", ui::ToolIcon::settings, 1, {Page::startup}}
};
constexpr std::array tabNames{L"HTTPS 검사", L"광고 필터", L"위험 사이트", L"DNS 서버", L"", L"차단 내역",
    L"앱 포트", L"기본 허용", L"", L"앱별 HTTPS", L"URL", L"실시간 요청", L"학습 현황", L"사이트", L"YouTube",L"앱별 정책"};
constexpr std::array policyNames{L"기본 보호",L"HTTPS 검사 제외",L"광고 필터 제외",L"네트워크 차단"};
constexpr std::array policyInfo{L"기본 설정에 따라 광고를 차단하고 HTTPS를 검사합니다.",
    L"도메인 차단은 유지합니다. 위험 주소와 검사 지정 규칙을 우선합니다.",
    L"광고 차단을 건너뜁니다. 위험 사이트 차단은 유지합니다.",
    L"Windows 방화벽에서 송수신을 차단합니다. Guard 종료 후에도 유지됩니다."};
constexpr std::array modeNames{L"연결 차단만 사용", L"전체 사이트 검사", L"지정한 호스트 검사"};

struct Snapshot {
    guard::Preferences preferences;
    guard::NetworkSettings network;
    std::vector<guard::BlockEntry> recent;
    std::vector<std::string> exceptions;
    guard::ProtectionStatus protection = guard::ProtectionStatus::unavailable;
    std::size_t hosts = 0;
    std::size_t elements = 0;
    std::size_t threats = 0;
    bool filtersFresh = false;
    bool certificateTrusted = false;
    bool automaticProtection = true;
    std::optional<bool> windowsStartup;
    std::wstring message;
    std::wstring toolbarPath;
};

struct PortUpdate {
    guard::AppPorts data;
    std::wstring message;
    bool changesRule = false;
};

struct HistoryUpdate {
    std::optional<std::vector<guard::BlockEntry>> recent;
    std::vector<std::string> exceptions;
};

struct Window {
    HWND main = nullptr, optionsWindow = nullptr;
    ui::Context mainUi, optionsUi;
    ui::ToolbarLayout toolbar;
    HWND dpiButton{}, switchButton = nullptr, refreshButton = nullptr, optionsButton = nullptr;
    HWND state = nullptr, description = nullptr, feedback = nullptr;
    HWND listsShortcut = nullptr, dnsShortcut = nullptr;
    std::array<HWND, sections.size()> nav{};
    std::array<HWND, 4> tabs{};
    HWND themeLabel = nullptr, activity{}, notices{}, telemetry{};
    std::array<HWND, 3> formLabel{}, formEdit{};
    std::array<HWND, 3> themes{};
    HWND pageTitle = nullptr, pageHelp = nullptr, optionState = nullptr, modeLabel = nullptr, mode = nullptr;
    HWND certTitle = nullptr, certDetail = nullptr;
    HWND entries = nullptr, address = nullptr, add = nullptr, remove = nullptr, use = nullptr;
    HWND test = nullptr, reset = nullptr, update = nullptr, catalog = nullptr, detectors = nullptr;
    HWND kakaoBannerButton = nullptr;
    guard::KakaoBanner kakaoBanner;
    bool kakaoBannerFailed = false;
    HWND defaultAllowlist = nullptr, inspectDomain = nullptr;
    HWND inspectionHost = nullptr, inspectionApp = nullptr, browseApp = nullptr, addAppException = nullptr, removeAppException = nullptr;
    HWND requestAddress = nullptr, addRequestRule = nullptr, removeRequestRule = nullptr;
    HWND appMode{},applyMode{};
    unsigned chosenMode{};
    HWND logDetails = nullptr, logAdd = nullptr, acceleration{}, clearCache{};
    HWND extensionFolder{}, aiToggle{}, aiTrain{}, aiRefresh{};
    guard::detection::Learning learning;
    bool readingLearning{}, training{};
    guard::detection::Snapshot analysis;
    std::vector<guard::RequestLogEntry> requestLog;
    guard::RequestLogCursor requestLogCursor;
    bool requestWatching = false;
    HWND automaticProtection = nullptr, windowsStartup = nullptr;
    HWND save = nullptr, issue = nullptr, trust = nullptr, revoke = nullptr;
    HWND allowHost = nullptr, revokeHost = nullptr, historyRefresh = nullptr;
    HWND allowDomain = nullptr, exceptionDomain = nullptr;
    HWND cancelException = nullptr;
    HWND compatibility = nullptr;
    HWND youtubeAds{}, hideShorts{}, youtubeNote{};
    std::string editingException;
    HWND portEntries = nullptr, portSwitch = nullptr, portRefresh = nullptr, portPath = nullptr;
    PortUpdate ports;
    std::vector<std::string> shownEntries;
    std::string shownResolver;
    std::wstring toolbarPath;
    Snapshot data;
    Page page = Page::protection;
    std::optional<Page> drawnPage;
    std::optional<guard::ProtectionStatus> drawnProtection;
    unsigned drawnMode = 0;
    bool drawnCertificateTrusted = false;
    UINT_PTR historyRequest = 0;
    bool historyReading = false;
    bool portsReading = false;
    bool dnsTesting = false;
    bool pending = false, closing = false, loaded = false;
    std::uint64_t noticeGeneration{},noticeSequence{};
    bool trayAdded = false, exitAfterStop = false, watching = false, viewingExceptions = false;
    UINT shellRestartMessage = 0;
    unsigned modeValue = 0;
    int header = ui::metrics::toolbarRow;
};

std::wstring wide(std::string_view value) { return {value.begin(), value.end()}; }

std::string text(HWND edit) {
    std::array<wchar_t, 4097> buffer{};
    const auto size = GetWindowTextW(edit, buffer.data(), static_cast<int>(buffer.size()));
    std::string result;
    for (const auto c : std::wstring_view(buffer.data(), static_cast<std::size_t>(size))) {
        if (c < 32 || c >= 127) throw std::invalid_argument("Expected ASCII");
        result.push_back(static_cast<char>(c));
    }
    const auto first = result.find_first_not_of(' ');
    if (first == result.npos) return {};
    return result.substr(first, result.find_last_not_of(' ') - first + 1);
}

Page current_view(const Window& w) {
    return w.page == Page::history && w.viewingExceptions ? Page::sites : w.page;
}

const Section& active_section(const Window& w) {
    for (const auto& section : sections)
        for (int i = 0; i < section.count; ++i)
            if (section.pages[i] == current_view(w)) return section;
    return sections.front();
}

HWND control(HWND parent, const wchar_t* type, const wchar_t* label, DWORD flags, int id = 0) {
    return CreateWindowExW(0, type, label, WS_CHILD | WS_VISIBLE | flags, 0, 0, 0, 0, parent,
                           reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
}

HWND button(HWND parent, const wchar_t* label, Id id) {
    const auto result = control(parent, L"BUTTON", label, WS_TABSTOP | BS_OWNERDRAW, id);
    const auto icon = [id] {
        switch (id) {
            case openLists: case filterCatalog: return ui::ToolIcon::filter;
            case openDns: return ui::ToolIcon::network;
            case addEntry: return ui::ToolIcon::add;
            case removeEntry: case removeCertificate: return ui::ToolIcon::remove;
            case selectEntry: case trustCertificate: return ui::ToolIcon::apply;
            case testEntry: return ui::ToolIcon::search;
            case resetEntries: return ui::ToolIcon::restore;
            case updateLists: return ui::ToolIcon::refresh;
            case saveProtection: return ui::ToolIcon::save;
            case createCertificate: return ui::ToolIcon::layerLock;
            case exceptionMenu: case inspectionMode: return ui::ToolIcon::chevronDown;
            case addException: case addDomainException: return ui::ToolIcon::apply;
            case removeException: return ui::ToolIcon::remove;
            case showExceptions: return ui::ToolIcon::files;
            case refreshHistory: case refreshPorts: case refreshAI: return ui::ToolIcon::refresh;
            default: return ui::ToolIcon::none;
        }
    }();
    const auto role = id == saveProtection || id == exceptionMenu ? ui::Button::primary : ui::Button::secondary;
    if (icon == ui::ToolIcon::none) (void)ui::style_button(result, role);
    else (void)ui::style_button(result, role, icon);
    return result;
}

void label(HWND control, const std::wstring& value) {
    const auto length = GetWindowTextLengthW(control);
    if (static_cast<std::size_t>(length) == value.size()) {
        std::array<wchar_t, 512> current{};
        if (value.size() < current.size() &&
            GetWindowTextW(control, current.data(), static_cast<int>(current.size())) == length && current.data() == value) return;
    }
    SetWindowTextW(control, value.c_str());
}

std::wstring display_name(std::string_view url) {
    const auto name = guard::endpoint_label(url);
    return wide(name.empty() ? url : name);
}

std::wstring count_label(std::size_t value) {
    const auto digits = std::to_wstring(value);
    std::wstring result;
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i && (digits.size() - i) % 3 == 0) result += L',';
        result += digits[i];
    }
    return result;
}

ui::Theme theme(guard::ThemePreference value) {
    if (value == guard::ThemePreference::light) return ui::Theme::light;
    if (value == guard::ThemePreference::dark) return ui::Theme::dark;
    return ui::system_theme();
}

const wchar_t* protection_result(guard::ProtectionResult value) {
    switch (value) {
        case guard::ProtectionResult::ok:
        case guard::ProtectionResult::active: return L"";
        case guard::ProtectionResult::proxyConflict: return L"Windows에 다른 프록시가 설정되어 있습니다.";
        case guard::ProtectionResult::untrustedCertificate: return L"옵션에서 HTTPS 인증서 신뢰를 완료하세요.";
        case guard::ProtectionResult::invalidSettings: return L"옵션의 HTTPS 검사 설정을 확인하세요.";
        case guard::ProtectionResult::recoveryFailed: return L"Windows 프록시를 복구하지 못했습니다.";
        default: return L"보호 상태를 바꾸지 못했습니다.";
    }
}

const wchar_t* status_label(guard::ProtectionStatus status) {
    switch (status) {
        case guard::ProtectionStatus::active: return L"보호 켜짐";
        case guard::ProtectionStatus::recoveryRequired: return L"프록시 복구 필요";
        case guard::ProtectionStatus::inactive: return L"보호 꺼짐";
        default: return L"상태 확인 불가";
    }
}

NOTIFYICONDATAW tray_icon(const Window& w) {
    NOTIFYICONDATAW icon{};
    icon.cbSize = sizeof(icon);
    icon.hWnd = w.main;
    icon.uID = 1;
    return icon;
}

void activity_notices(Window& w) {
    if (!w.trayAdded) return;
    const auto data=guard::read_activity(true);
    if (!data) return;
    if (data->generation!=w.noticeGeneration || data->sequence<w.noticeSequence) {
        w.noticeGeneration=data->generation;
        w.noticeSequence=0;
    }
    std::wstring summary;
    unsigned count=0;
    for (const auto& row:data->rows) {
        if (row.serial<=w.noticeSequence) continue;
        if (++count>3) continue;
        std::wstring app=row.app.data();
        if (!summary.empty()) summary+=L"\n";
        summary+=app.substr(app.find_last_of(L"\\/")+1)+L" → ";
        for (auto p=row.host.data();*p;++p) summary+=wchar_t(*p);
    }
    w.noticeSequence=data->sequence;
    if (!count) return;
    auto icon=tray_icon(w);
    icon.uFlags=NIF_INFO;
    icon.dwInfoFlags=NIIF_INFO|NIIF_NOSOUND;
    if (count>3) summary+=L"\n외 "+std::to_wstring(count-3)+L"개 앱";
    wcscpy_s(icon.szInfoTitle,L"FW3 Guard · 처음 관찰한 앱의 외부 요청");
    wcsncpy_s(icon.szInfo,summary.c_str(),_TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY,&icon);
}

void update_tray(Window& w) {
    auto icon = tray_icon(w);
    icon.uFlags = NIF_TIP | NIF_SHOWTIP;
    const std::wstring title = L"FW3 Guard · " + std::wstring(w.pending ? L"처리 중" : status_label(w.data.protection));
    wcsncpy_s(icon.szTip, title.c_str(), _TRUNCATE);
    if (w.trayAdded && Shell_NotifyIconW(NIM_MODIFY, &icon)) return;
    icon.uFlags |= NIF_ICON | NIF_MESSAGE;
    icon.uCallbackMessage = trayEvent;
    icon.hIcon = ui::load_tray_icon(GetModuleHandleW(nullptr),120);
    if (!icon.hIcon) icon.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101));
    w.trayAdded = Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    if (w.trayAdded) {
        KillTimer(w.main, trayRetryTimer);
        icon.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &icon);
    } else {
        SetTimer(w.main, trayRetryTimer, 4000, nullptr);
    }
}

void show_dashboard(Window& w) {
    if (IsIconic(w.main)) ShowWindow(w.main, SW_RESTORE);
    else if (!IsWindowVisible(w.main)) ui::show_window(w.main, dashboardPlacement, SW_SHOW);
    SetForegroundWindow(w.main);
}

Snapshot read_snapshot(std::wstring message, bool appLaunch) {
    Snapshot result;
    result.preferences = guard::read_preferences();
    result.automaticProtection = guard::automatic_protection_enabled();
    result.windowsStartup = guard::windows_startup_enabled();
    result.protection = guard::protection_status();
    if (appLaunch && result.automaticProtection && result.protection != guard::ProtectionStatus::active) {
        const auto failure = protection_result(guard::start_protection(result.preferences.protection));
        if (*failure) message = std::wstring(L"광고 차단을 자동으로 켜지 못했습니다. ") + failure;
        result.protection = guard::protection_status();
    }
    result.network = guard::read_network_settings();
    result.recent = guard::recent_blocks();
    result.exceptions = guard::quick_exceptions();
    const auto cache = guard::filter_summary();
    result.hosts = cache.hosts;
    result.elements = cache.elements;
    result.threats = cache.threats;
    result.filtersFresh = cache.fresh;
    const auto& p = result.preferences.protection;
    if (!p.certificate.empty()) result.certificateTrusted = guard::protection_certificate_is_trusted(p);
    result.message = std::move(message);
    const auto directory = guard::guard_data_path();
    if (!directory.empty()) {
        std::error_code error;
        std::filesystem::create_directories(directory, error);
        if (!error) result.toolbarPath = (directory / L"toolbar.bin").wstring();
    }
    return result;
}

void layout_main(Window& window) {
    const auto& c = window.mainUi;
    RECT rect{};
    GetClientRect(window.main, &rect);
    const auto width = c.dip(rect.right);
    const int row = ui::metrics::toolbarRow;
    const int tool = ui::metrics::toolbarButton;
    ui::place(window.optionsButton, c.rect(width - 38, 4, width - 38 + tool, 4 + tool));
    ui::place(window.refreshButton, c.rect(width - 70, 4, width - 70 + tool, 4 + tool));
    window.toolbar.place(c.rect(8, 0, width - 80, row), {{{window.switchButton, 118}}, {{window.dpiButton, 158}}}, c.px(8), rect.right - c.px(8));
    window.header = row * static_cast<int>(window.toolbar.rows());
    const int top = window.header;
    ui::place(window.state, c.rect(65, top + 34, width - 45, top + 63));
    ui::place(window.description, c.rect(65, top + 69, width - 45, top + 114));
    const auto mid = width / 2;
    ui::place(window.listsShortcut, c.rect(24, top + 139, mid - 6, top + 174));
    ui::place(window.dnsShortcut, c.rect(mid + 6, top + 139, width - 24, top + 174));
    ui::place(window.feedback, c.rect(24, top + 192, width - 24, top + 234));
    InvalidateRect(window.main, nullptr, TRUE);
}

void layout_options(Window& w) {
    const auto& c = w.optionsUi;
    RECT rect{};
    GetClientRect(w.optionsWindow, &rect);
    const int right = c.dip(rect.right) - 24;
    const int bottom = c.dip(rect.bottom);
    constexpr int left = 192;
    std::vector<ui::WindowPlacement> placements;
    placements.reserve(48);
    const auto place = [&](HWND control, RECT bounds) { placements.push_back({control, bounds}); };
    for (std::size_t i = 0; i < w.nav.size(); ++i) {
        const int top = 16 + static_cast<int>(i) * 42;
        place(w.nav[i], c.rect(0, top, 155, top + 36));
    }
    const bool showCatalog = w.page == Page::filters || w.page == Page::threats;
    place(w.optionState, c.rect(left, bottom - 53, right, bottom - 12));
    place(w.pageTitle, c.rect(left + 25, 12, right - (showCatalog || w.page == Page::ai || w.page == Page::history || w.page == Page::requestLog ? 140 : 0), 44));
    const auto& section = active_section(w);
    if (section.count > 1) {
        const int span = right - left + 4;
        for (int i = 0; i < section.count; ++i)
            place(w.tabs[i], c.rect(left + i * span / section.count, 50, left + (i + 1) * span / section.count - 4, 81));
    }
    place(w.pageHelp, c.rect(left, section.count > 1 ? 86 : 56, right, 107));
    place(w.extensionFolder, c.rect(right - 126, 12, right, 42));
    place(w.catalog, c.rect(right - 126, 12, right, 42));
    place(w.youtubeAds, c.rect(left, 112, right, 150));
    place(w.hideShorts, c.rect(left, 162, right, 200));
    place(w.youtubeNote, c.rect(left, 212, right, 282));
    place(w.automaticProtection, c.rect(left, 112, right, 148));
    place(w.windowsStartup, c.rect(left, 160, right, 196));
    place(w.modeLabel, c.rect(left, 112, right, 132));
    place(w.mode, c.rect(left, 135, left + 210, 164));
    for (std::size_t i = 0; i < w.formLabel.size(); ++i) {
        const int top = 174 + static_cast<int>(i) * 52;
        place(w.formLabel[i], c.rect(left, top, right, top + 19));
        if (i < w.formEdit.size()) place(w.formEdit[i], c.rect(left, top + 22, right, top + 49));
    }
    const int certY = w.modeValue == 2 ? 327 : 242;
    const int certificateActions = certY + 64;
    const int saveY = bottom - 86;
    place(w.issue, c.rect(left, certificateActions, left + 118, certificateActions + 32));
    place(w.trust, c.rect(left + 126, certificateActions, left + 247, certificateActions + 32));
    const int revokeX = left + (w.data.certificateTrusted ? 126 : 255);
    place(w.revoke, c.rect(revokeX, certificateActions, revokeX + 115, certificateActions + 32));
    place(w.save, c.rect(right - 133, saveY, right, saveY + 32));
    place(w.certTitle, c.rect(left + 13, certY + 7, right - 13, certY + 27));
    place(w.certDetail, c.rect(left + 13, certY + 29, right - 13, certY + 52));
    const int listBottom = bottom - (w.page == Page::history ? 112 :
        w.page == Page::dns || w.page == Page::threats || w.page == Page::requestExceptions ? 148 : 179);
    const int allowlistBottom = bottom - 120;
    place(w.entries, c.rect(left, 112, right, w.page == Page::allowlist ? allowlistBottom : listBottom));
    place(w.defaultAllowlist, c.rect(left, allowlistBottom + 13, left + 218, allowlistBottom + 45));
    place(w.inspectDomain, c.rect(right - 168, allowlistBottom + 13, right, allowlistBottom + 45));
    place(w.appMode,c.rect(left,listBottom+83,right-128,listBottom+115));
    place(w.applyMode,c.rect(right-120,listBottom+83,right,listBottom+115));
    place(w.inspectionHost, c.rect(left, listBottom + 9, right, listBottom + 37));
    place(w.inspectionApp, c.rect(left, listBottom + 45, right - 100, listBottom + 73));
    place(w.browseApp, c.rect(right - 92, listBottom + 45, right, listBottom + 73));
    place(w.addAppException, c.rect(left, listBottom + 83, left + 114, listBottom + 115));
    place(w.removeAppException, c.rect(left + 124, listBottom + 83, left + 238, listBottom + 115));
    place(w.requestAddress, c.rect(left, listBottom + 12, right, listBottom + 40));
    place(w.addRequestRule, c.rect(left, listBottom + 51, left + 114, listBottom + 82));
    place(w.removeRequestRule, c.rect(left + 124, listBottom + 51, left + 238, listBottom + 82));
    place(w.logDetails, c.rect(left, listBottom + 10, right, listBottom + 73));
    place(w.acceleration,c.rect(right-120,12,right,44));
    place(w.clearCache,c.rect(right-130,listBottom+82,right,listBottom+113));
    place(w.logAdd, c.rect(left, listBottom + 82, left + 182, listBottom + 113));
    place(w.aiToggle,c.rect(left,356,right-236,390));
    place(w.aiTrain,c.rect(right-228,356,right-116,390));
    place(w.aiRefresh,c.rect(right-108,356,right,390));
    place(w.address, c.rect(left, listBottom + 12, right - 96, listBottom + 40));
    place(w.add, c.rect(right - 88, listBottom + 12, right, listBottom + 40));
    place(w.remove, c.rect(left, listBottom + 51, left + 80, listBottom + 82));
    place(w.reset, c.rect(left + 89, listBottom + 51, left + 185, listBottom + 82));
    place(w.update, c.rect(right - 118, listBottom + 51, right, listBottom + 82));
    const auto switchGap = left + (right - left) / 2;
    place(w.detectors, c.rect(left, listBottom + 91, switchGap - 4, listBottom + 117));
    place(w.kakaoBannerButton, c.rect(switchGap + 4, listBottom + 91, right, listBottom + 117));
    place(w.test, c.rect(right - 221, listBottom + 51, right - 115, listBottom + 82));
    place(w.use, c.rect(right - 107, listBottom + 51, right, listBottom + 82));
    const int row = listBottom + 13;
    place(w.allowHost, c.rect(left, row, left + 122, row + 32));
    place(w.compatibility, c.rect(right - 120, 12, right, 44));
    place(w.exceptionDomain, c.rect(left, row, right - 228, row + 32));
    place(w.allowDomain, c.rect(right - 220, row, right - 110, row + 32));
    place(w.revokeHost, c.rect(right - 102, row, right, row + 32));
    place(w.cancelException, c.rect(right - 102, row, right, row + 32));
    place(w.historyRefresh, c.rect(right - 108, row, right, row + 32));
    const int portBottom = bottom - 152;
    place(w.portEntries, c.rect(left, 112, right, portBottom));
    place(w.portSwitch, c.rect(left, portBottom + 12, left + 220, portBottom + 44));
    place(w.portRefresh, c.rect(right - 108, portBottom + 12, right, portBottom + 44));
    place(w.portPath, c.rect(left, portBottom + 53, right, portBottom + 80));
    place(w.activity, c.rect(left,204,right,240));
    place(w.notices, c.rect(left,248,right,284));
    place(w.telemetry, c.rect(left,292,right,328));
    place(w.themeLabel, c.rect(left,346,right,370));
    const int themeWidth = (right - left - 16) / 3;
    for (int i = 0; i < 3; ++i) {
        const int x = left + i * (themeWidth + 8);
        place(w.themes[i], c.rect(x, 375, x + themeWidth, 409));
    }
    ui::place_windows(placements);
    InvalidateRect(w.optionsWindow, nullptr, FALSE);
}

void tune_options(Window& w) {
    auto& c = w.optionsUi;
    (void)c.update_resources(GetDpiForWindow(w.optionsWindow), theme(w.data.preferences.theme));
    c.apply_window_theme(w.optionsWindow);
    for (auto item : {w.pageHelp, w.optionState, w.entries, w.address, w.add, w.remove, w.use, w.test, w.reset,
                      w.update, w.catalog, w.save, w.issue, w.trust, w.revoke, w.mode, w.certDetail,
                      w.allowHost, w.revokeHost, w.historyRefresh, w.allowDomain, w.exceptionDomain,
                      w.cancelException, w.portEntries, w.extensionFolder, w.aiRefresh, w.aiTrain,
                      w.portSwitch, w.portRefresh, w.portPath, w.kakaoBannerButton}) c.set_font(item);
    c.set_font(w.modeLabel, ui::Type::strong);
    c.set_font(w.certTitle, ui::Type::strong);
    c.set_font(w.pageTitle, ui::Type::title);
    c.set_font(w.themeLabel, ui::Type::strong);
    for (std::size_t i = 0; i < w.nav.size(); ++i)
        (void)ui::style_tool_button(w.nav[i], c, sections[i].icon, ui::ToolLabel::navigation);
    for (auto item : w.tabs) (void)ui::style_tool_button(item, c, ui::ToolIcon::none, ui::ToolLabel::segment);
    for (auto item : w.themes) (void)ui::style_tool_button(item, c, ui::ToolIcon::none, ui::ToolLabel::segment);
    for (auto item : w.formLabel) c.set_font(item, ui::Type::strong);
    for (auto item : w.formEdit) {
        c.set_font(item);
        ui::style_dialog_field(item, c);
    }
    ui::style_dialog_field(w.address, c);
    ui::style_dialog_field(w.exceptionDomain, c);
    ui::style_dialog_field(w.inspectionHost, c);
    ui::style_dialog_field(w.inspectionApp, c);
    ui::style_dialog_field(w.requestAddress, c);
    ui::style_dialog_field(w.logDetails, c);
    ui::style_dialog_field(w.portPath, c);
    c.set_font(w.youtubeNote);
    for (auto item : {w.youtubeAds, w.hideShorts})
        (void)ui::style_tool_button(item, c, ui::ToolIcon::none, ui::ToolLabel::toggle, true);
    (void)ui::style_tool_button(w.acceleration,c,ui::ToolIcon::none,ui::ToolLabel::toggle,true);
    c.set_font(w.clearCache);
    c.set_font(w.appMode);
    c.set_font(w.applyMode);
    (void)ui::style_tool_button(w.compatibility, c, ui::ToolIcon::none, ui::ToolLabel::toggle, true);
    (void)ui::style_tool_button(w.detectors, c, ui::ToolIcon::none, ui::ToolLabel::toggle, true);
    (void)ui::style_tool_button(w.kakaoBannerButton, c, ui::ToolIcon::none, ui::ToolLabel::toggle, true);
    (void)ui::style_tool_button(w.defaultAllowlist, c, ui::ToolIcon::none, ui::ToolLabel::toggle, true);
    (void)ui::style_tool_button(w.automaticProtection, c, ui::ToolIcon::none, ui::ToolLabel::toggle, true);
    (void)ui::style_tool_button(w.aiToggle,c,ui::ToolIcon::none,ui::ToolLabel::toggle,true);
    for (HWND button:{w.activity,w.notices,w.telemetry})
        (void)ui::style_tool_button(button,c,ui::ToolIcon::none,ui::ToolLabel::toggle,true);
    (void)ui::style_tool_button(w.windowsStartup, c, ui::ToolIcon::none, ui::ToolLabel::toggle, true);
    (void)ui::style_tool_button(w.portSwitch, c, ui::ToolIcon::none, ui::ToolLabel::toggle, true);
    SendMessageW(w.entries, LB_SETITEMHEIGHT, 0, c.px(49));
    SendMessageW(w.portEntries, LB_SETITEMHEIGHT, 0, c.px(49));
    (void)ui::style_scrollbars(c, w.entries);
    (void)ui::style_scrollbars(c, w.portEntries);
    c.release_previous_fonts();
    layout_options(w);
}

void tune_main(Window& w) {
    auto& c = w.mainUi;
    (void)c.update_resources(GetDpiForWindow(w.main), theme(w.data.preferences.theme));
    c.apply_window_theme(w.main);
    c.set_font(w.state, ui::Type::title);
    for (auto item : {w.description, w.feedback, w.listsShortcut, w.dnsShortcut}) c.set_font(item);
    (void)ui::style_tool_button(w.dpiButton, c, ui::ToolIcon::none, ui::ToolLabel::toggle);
    (void)ui::style_tool_button(w.switchButton, c, ui::ToolIcon::none, ui::ToolLabel::toggle);
    (void)ui::style_tool_button(w.refreshButton, c, ui::ToolIcon::refresh, ui::ToolLabel::iconOnly);
    (void)ui::style_tool_button(w.optionsButton, c, ui::ToolIcon::settings, ui::ToolLabel::iconOnly);
    c.release_previous_fonts();
    layout_main(w);
    if (w.optionsWindow) tune_options(w);
}

void show_controls(std::initializer_list<HWND> controls, bool visible) {
    for (auto item : controls) {
        const bool shown = (GetWindowLongPtrW(item, GWL_STYLE) & WS_VISIBLE) != 0;
        if (shown != visible) ShowWindow(item, visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    }
}

void enable_control(HWND control, bool enabled) {
    if ((IsWindowEnabled(control) != FALSE) != enabled) EnableWindow(control, enabled);
}

void check_control(HWND control, bool checked) {
    const auto state = checked ? BST_CHECKED : BST_UNCHECKED;
    if (SendMessageW(control, BM_GETCHECK, 0, 0) != state) SendMessageW(control, BM_SETCHECK, state, 0);
}

std::string selected_row_key(const Window& w) {
    const auto index = SendMessageW(w.entries, LB_GETCURSEL, 0, 0);
    if (index < 0 || static_cast<std::size_t>(index) >= w.shownEntries.size()) return {};
    return w.shownEntries[static_cast<std::size_t>(index)];
}

std::string selected_entry(const Window& w) {
    auto key = selected_row_key(w);
    if (w.page == Page::history && !w.viewingExceptions) key.erase(std::min(key.find('\t'), key.size()));
    return key;
}

bool inspects_domain(const Window& w, std::string_view domain) {
    return std::ranges::find(w.data.network.inspectedDomains, domain) != w.data.network.inspectedDomains.end();
}

void update_allowlist_button(Window& w) {
    const auto domain = selected_entry(w);
    const bool inspect = inspects_domain(w, domain);
    label(w.inspectDomain, inspect ? L"기본 허용 복원" : L"선택한 도메인 검사");
    enable_control(w.inspectDomain, !w.pending && !domain.empty() && (inspect || w.data.network.defaultAllowedSites));
}

const guard::AppInspectionException* selected_app_exception(const Window& w) {
    const auto index = SendMessageW(w.entries, LB_GETCURSEL, 0, 0);
    const auto& rules = w.data.network.appInspectionExceptions;
    if (index < 0 || static_cast<std::size_t>(index) >= rules.size()) return nullptr;
    return &rules[static_cast<std::size_t>(index)];
}

const guard::RequestLogEntry* selected_request(const Window& w) {
    const auto index = SendMessageW(w.entries, LB_GETCURSEL, 0, 0);
    if (index < 0 || static_cast<std::size_t>(index) >= w.requestLog.size()) return nullptr;
    return &w.requestLog[static_cast<std::size_t>(index)];
}

std::string request_address(const guard::RequestLogEntry& entry) {
    return std::string(entry.secure ? "https://" : "http://") + entry.host + entry.target;
}

struct EventStyle {
    const wchar_t* name;
    ui::IndicatorTone tone;
};

EventStyle event_style(guard::BlockReason reason, std::string_view source) {
    using enum guard::EventKind;
    switch (guard::event_kind(reason, source)) {
        case siteDenied: return {L"사이트 접속 거부", ui::IndicatorTone::orange};
        case connectionFailure: return {L"연결 실패", ui::IndicatorTone::yellow};
        case aiBlock: return {L"AI 차단", ui::IndicatorTone::violet};
        case guardBlock: return {L"Guard 차단", ui::IndicatorTone::red};
        default: return {L"통과", ui::IndicatorTone::green};
    }
}

const wchar_t* compatibility_note(std::string_view source) {
    using namespace guard;
    if (source == compatibilitySource) return L"자동 호환 · 직접 연 페이지 재시도";
    if (source == challengeSource) return L"자동 호환 · 추가 인증 요청 감지";
    if (source == repeatedSource) return L"자동 호환 · 5초 내 403 응답 3회";
    if (source == activeSource) return L"자동 호환 중 · 기존 연결에서 거부";
    if (source == waitingSource) return L"호환 대기 · 5초 내 3회 미만";
    if (source == disabledSource) return L"자동 호환 꺼짐";
    if (source == unknownAppSource) return L"호환 제외 · 앱 확인 실패";
    if (source == policySource) return L"호환 제외 · 차단 규칙 또는 검사 지정";
    if (source == unsafeSource) return L"호환 제외 · 요청 방식 또는 인증 조건";
    if (source == fullSource) return L"호환 보류 · 임시 목록 가득 참";
    return nullptr;
}

std::wstring request_rule(const guard::RequestLogEntry& entry) {
    if (entry.reason == guard::BlockReason::siteDenied)
        if (const auto note = compatibility_note(entry.source)) return note;
    if (entry.rule == "Filtered HTML cache") return L"필터링한 페이지 재사용";
    if (entry.rule == "Temporary HTTPS compatibility") return L"자동 호환 · 앱의 HTTPS 직접 협상";
    if (entry.reason == guard::BlockReason::siteDenied)
        return entry.rule == "Cloudflare challenge" ? L"추가 인증 요청" : L"서버 응답";
    if (guard::event_kind(entry.reason, entry.source) == guard::EventKind::aiBlock) return L"사용자가 광고로 지정한 이미지";
    if (entry.reason == guard::BlockReason::inspectionFailure) {
        if (entry.source.find("DNS") != std::string::npos) return L"주소 확인 실패";
        if (entry.source.find("TCP") != std::string::npos) return L"서버 연결 실패";
        if (entry.source.ends_with("temporary tunnel")) return L"검사 인증서 거부 · 2분간 자동 호환";
        if (entry.source.find("certificate") != std::string::npos) return L"인증서 확인 실패";
        if (entry.source.find("TLS") != std::string::npos) return L"TLS 협상 실패";
        if (entry.source.starts_with("Response")) return L"서버 응답 실패";
        return L"요청 전달 실패";
    }
    return entry.rule.empty() ? L"적용된 규칙 없음" : wide(entry.rule);
}

bool log_has_path_exception(const guard::RequestLogEntry& entry) {
    return !entry.target.empty() && entry.reason == guard::BlockReason::path;
}

bool log_has_host_exception(const guard::RequestLogEntry& entry) {
    return entry.reason == guard::BlockReason::builtIn || entry.reason == guard::BlockReason::subscription ||
           entry.reason == guard::BlockReason::siteDenied;
}

void update_request_log_details(Window& w) {
    const auto entry = selected_request(w);
    const bool path = entry && log_has_path_exception(*entry);
    const bool host = entry && log_has_host_exception(*entry);
    label(w.logAdd, host ? L"호스트 예외 추가" : L"URL 예외 추가");
    enable_control(w.logAdd, !w.pending && (path || host));
    if (!entry) {
        label(w.logDetails, L"");
        return;
    }
    std::wstring detail = wide(request_address(*entry));
    detail += L"\r\n";
    if (!entry->source.empty()) detail += wide(entry->source) + L" · ";
    detail += request_rule(*entry);
    label(w.logDetails, detail);
}

const guard::AppPort* selected_port(const Window& w) {
    const auto index = SendMessageW(w.portEntries, LB_GETCURSEL, 0, 0);
    if (index < 0 || static_cast<std::size_t>(index) >= w.ports.data.entries.size()) return nullptr;
    return &w.ports.data.entries[static_cast<std::size_t>(index)];
}

std::wstring port_name(const guard::AppPort& row) {
    if (!row.appName.empty()) return row.appName;
    if (!row.pids.empty()) return L"소유자 미확인 (PID " + std::to_wstring(row.pids.front()) + L")";
    return L"소유자 미확인";
}

std::wstring port_number(const guard::AppPort& row) {
    return std::wstring(guard::port_protocol_name(row.protocol)) + L" " + std::to_wstring(row.port);
}

auto history_row_identity(const guard::BlockEntry& entry) {
    return std::tie(entry.host, entry.reason, entry.source, entry.executable);
}

std::wstring_view history_app_label(const guard::BlockEntry& entry) {
    const auto name = entry.app_name();
    return name.empty() ? std::wstring_view(L"요청 앱 미확인") : name;
}

void populate_entries(Window& w, bool dns, bool history) {
    const auto previous = selected_row_key(w);
    const auto previousIndex = SendMessageW(w.entries, LB_GETCURSEL, 0, 0);
    const auto top = SendMessageW(w.entries, LB_GETTOPINDEX, 0, 0);
    const auto topHost = top >= 0 && static_cast<std::size_t>(top) < w.shownEntries.size() ? w.shownEntries[top] : std::string{};
    std::vector<std::string> entries;
    if (history) {
        if (w.viewingExceptions) entries = w.data.exceptions;
        else for (const auto& entry : w.data.recent) {
            const auto path = std::filesystem::path(entry.executable).u8string();
            auto key = entry.host + '\t' + std::to_string(static_cast<unsigned>(entry.reason)) + '\t' + entry.source + '\t';
            key.append(reinterpret_cast<const char*>(path.data()), path.size());
            entries.push_back(std::move(key));
        }
    } else if (w.page == Page::allowlist) {
        const auto sites = guard::default_allowed_sites();
        entries.reserve(sites.size());
        for (const auto& site : sites) entries.emplace_back(site.domain);
    } else if (w.page==Page::apps) {
        for (const auto& rule:w.data.network.apps) {
            const auto path=std::filesystem::path(rule.executable);
            const auto file=path.filename().u8string();
            const auto full=path.u8string();
            auto key=std::string(reinterpret_cast<const char*>(file.data()),file.size())+'\t';
            key.append(reinterpret_cast<const char*>(full.data()),full.size());
            key+='\t';
            key+=guard::app_mode_name(rule.mode);
            entries.push_back(std::move(key));
        }
    } else if (w.page == Page::appInspection) {
        for (const auto& rule : w.data.network.appInspectionExceptions) {
            const auto path = std::filesystem::path(rule.executable).u8string();
            auto key = rule.host + '\t';
            key.append(reinterpret_cast<const char*>(path.data()), path.size());
            entries.push_back(std::move(key));
        }
    } else if (w.page == Page::requestExceptions) {
        for (const auto& rule : w.data.network.requestInspectionExceptions) {
            entries.push_back(guard::inspection_request_url(rule));
        }
    } else if (w.page == Page::requestLog) {
        entries.reserve(w.requestLog.size());
        const auto generation = std::to_string(w.requestLogCursor.generation) + ':';
        for (const auto& row : w.requestLog) entries.push_back(generation + std::to_string(row.id));
    } else entries = w.page == Page::filters ? w.data.network.filters :
        w.page == Page::threats ? w.data.network.threats : w.data.network.resolvers;
    const auto resolver = dns ? w.data.network.activeResolver : std::string{};
    if (entries == w.shownEntries && resolver == w.shownResolver) {
        if (history || w.drawnPage != w.page) InvalidateRect(w.entries, nullptr, TRUE);
        return;
    }
    w.shownEntries = std::move(entries);
    w.shownResolver = resolver;
    SendMessageW(w.entries, WM_SETREDRAW, FALSE, 0);
    SendMessageW(w.entries, LB_RESETCONTENT, 0, 0);
    int index = 0;
    int chosen = history && w.viewingExceptions && previousIndex >= 0 && !w.shownEntries.empty() ?
        static_cast<int>(std::min<std::size_t>(previousIndex, w.shownEntries.size() - 1)) : 0;
    for (const auto& url : w.shownEntries) {
        auto caption = w.page == Page::requestLog ?
            wide(request_address(w.requestLog[static_cast<std::size_t>(index)])) : display_name(url.substr(0, url.find('\t')));
        if (dns && url == w.data.network.activeResolver) caption += L" (사용 중)";
        if (history && !w.viewingExceptions) {
            caption += L" · ";
            const auto& row = w.data.recent[static_cast<std::size_t>(index)];
            caption += event_style(row.reason, row.source).name;
            caption += L" · ";
            caption += history_app_label(row);
        }
        SendMessageW(w.entries, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(caption.c_str()));
        if (url == previous || (previous.empty() && dns && url == w.data.network.activeResolver)) chosen = index;
        ++index;
    }
    if (!w.shownEntries.empty()) {
        SendMessageW(w.entries, LB_SETCURSEL, chosen, 0);
        if (history && top > 0) {
            const auto restored = std::ranges::find(w.shownEntries, topHost);
            if (restored != w.shownEntries.end()) SendMessageW(w.entries, LB_SETTOPINDEX, restored - w.shownEntries.begin(), 0);
        }
    }
    SendMessageW(w.entries, WM_SETREDRAW, TRUE, 0);
    RedrawWindow(w.entries, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
}

std::wstring traffic_summary() {
    const auto s=guard::traffic_stats();
    return L"필터 캐시  "+std::to_wstring(s.hits)+L"회  ·  재사용 "+std::to_wstring(s.saved/1024)+
           L" KB  ·  제거 "+std::to_wstring(s.removed)+L" B  ·  차단 "+std::to_wstring(s.blocked)+L"건";
}

void poll_request_log(Window& w) {
    auto rows = guard::read_request_log(true, &w.requestLogCursor);
    if (!rows) return;
    label(w.pageHelp,traffic_summary());
    w.requestLog = std::move(*rows);
    populate_entries(w, false, false);
    update_request_log_details(w);
}

void watch_request_log(Window& w, bool visible) {
    const bool watch = visible && w.page == Page::requestLog;
    if (watch == w.requestWatching) return;
    if (watch) {
        w.requestWatching = SetTimer(w.optionsWindow, requestLogTimer, 750, nullptr) != 0;
        poll_request_log(w);
    } else {
        KillTimer(w.optionsWindow, requestLogTimer);
        w.requestWatching = false;
    }
}

bool has_site_exception(const Window& w, std::string_view host) {
    return std::ranges::any_of(w.data.exceptions, [&](const auto& exception) {
        return guard::site_exception_matches(host, exception);
    });
}

const guard::BlockEntry* selected_app_failure(const Window& w) {
    if (w.viewingExceptions) return nullptr;
    const auto index = SendMessageW(w.entries, LB_GETCURSEL, 0, 0);
    if (index < 0 || static_cast<std::size_t>(index) >= w.data.recent.size()) return nullptr;
    const auto& entry = w.data.recent[static_cast<std::size_t>(index)];
    const bool failed = entry.reason == guard::BlockReason::inspectionFailure || entry.reason == guard::BlockReason::siteDenied;
    return failed && !entry.executable.empty() ? &entry : nullptr;
}

void update_history_buttons(Window& w) {
    const auto selected = selected_entry(w);
    const bool editing = !w.editingException.empty();
    enable_control(w.allowHost, !w.pending && !selected.empty());
    label(w.allowHost, !selected.empty() && has_site_exception(w, selected) ? L"예외 관리" : L"예외 추가");
    show_controls({w.revokeHost}, w.viewingExceptions && !editing);
    enable_control(w.revokeHost, !w.pending && !editing && std::ranges::find(w.data.exceptions, selected) != w.data.exceptions.end());
    enable_control(w.allowDomain, !w.pending && (w.viewingExceptions ?
        GetWindowTextLengthW(w.exceptionDomain) > 0 : !selected.empty()));
    show_controls({w.cancelException}, w.viewingExceptions && editing);
    enable_control(w.cancelException, !w.pending);
    ui::set_tool_button_enabled(w.compatibility, !w.pending);
    check_control(w.compatibility, w.data.network.autoCompatibility);
    label(w.allowDomain, editing ? L"변경 저장" : L"도메인 추가");
}

void clear_exception_edit(Window& w) {
    if (w.editingException.empty()) return;
    w.editingException.clear();
    if (w.optionsWindow) label(w.exceptionDomain, L"");
}

std::wstring history_status(const Window& w) {
    if (!w.viewingExceptions) {
        const auto index = SendMessageW(w.entries, LB_GETCURSEL, 0, 0);
        if (index >= 0 && static_cast<size_t>(index) < w.data.recent.size()) {
            const auto& row = w.data.recent[index];
            switch (guard::event_kind(row.reason, row.source)) {
                case guard::EventKind::siteDenied:
                    if (has_site_exception(w, row.host)) return L"사이트가 거부한 과거 요청입니다. 현재는 예외가 적용되어 있습니다.";
                    if (const auto note = compatibility_note(row.source)) {
                        if (guard::activated_compatibility(row.source))
                            return std::wstring(note) + L". 이 앱과 호스트의 새 연결에 10분간 적용됩니다. 사이트 인증은 유지됩니다.";
                        return note;
                    }
                    return L"사이트가 403을 반환했습니다. Guard의 차단 규칙으로 거부된 요청이 아닙니다.";
                case guard::EventKind::connectionFailure:
                    return L"HTTPS 검사 또는 서버 연결에 실패했습니다. 차단 규칙으로 거부된 요청이 아닙니다.";
                case guard::EventKind::aiBlock:
                    return L"기존 광고 지정 규칙으로 차단한 이미지입니다.";
                default: break;
            }
        }
    }
    return w.viewingExceptions ? L"사이트 예외 " + count_label(w.data.exceptions.size()) + L"개" :
        L"최근 " + count_label(w.data.recent.size()) + L"개 · 보호를 끄면 내역이 지워집니다.";
}

void update_history_view(Window& w, bool rowsChanged) {
    if (!w.optionsWindow || w.page != Page::history) return;
    if (rowsChanged) populate_entries(w, false, true);
    else InvalidateRect(w.entries, nullptr, FALSE);
    update_history_buttons(w);
    label(w.optionState, w.pending ? L"처리 중…" : w.data.message.empty() ? history_status(w) : w.data.message);
}

void request_learning(Window& w, bool train = false) {
    if (w.readingLearning || !w.analysis.installed) return;
    w.readingLearning = true;
    w.training = train;
    try {
        std::thread([handle=w.main, train] {
            auto result = std::make_unique<guard::detection::Learning>();
            try { *result = guard::detection::learning(train); } catch (...) {}
            if (PostMessageW(handle, learningCompleted, 0, reinterpret_cast<LPARAM>(result.get()))) result.release();
        }).detach();
    } catch (...) {
        w.readingLearning = w.training = false;
        w.learning = {};
    }
}

void paint_learning(HDC dc, Window& w, int right) {
    const auto& c = w.optionsUi;
    const auto& colors = c.colors();
    const auto& data = w.learning;
    const bool ready = data.valid && w.analysis.installed;
    constexpr int left = 192;
    constexpr UINT flags = DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX;
    auto text = [&](int x, int y, int end, const std::wstring& value, ui::Type font, COLORREF color) {
        c.text(dc, c.rect(x,y,end,y+26), value.c_str(), font, color, flags);
    };
    auto count = [&](unsigned n) { return ready ? count_label(n) + L"건" : std::wstring(L"—"); };
    const int span = right - left + 8;
    const std::array captions{L"전체 판정", L"광고", L"정상"};
    const std::array values{data.total, data.ads, data.total - data.ads};
    for (int i=0; i<3; ++i) {
        const int x = left + span*i/3, end = left + span*(i+1)/3 - 8;
        ui::fill(dc,c.rect(x,112,end,185),colors.surface);
        text(x+13,118,end-8,captions[i],ui::Type::caption,colors.muted);
        text(x+13,146,end-8,count(values[i]),ui::Type::title,colors.text);
    }
    ui::fill(dc,c.rect(left,196,right,342),colors.surface);
    const int x=left+14, end=right-14;
    text(x,205,end,ready ? (data.personal ? L"개인 모델 사용 중" : L"기본 모델 사용 중") :
        !w.analysis.installed ? L"AI 모듈 미설치" : w.readingLearning ? L"모델 확인 중…" : L"모델 상태를 읽지 못했습니다",
        ui::Type::strong,colors.text);
    if (!ready) {
        text(x,244,end,w.analysis.installed ? L"학습 상태를 확인하려면 새로 고침을 누르세요." :
            L"FW3 Guard 설치를 복구한 뒤 다시 시도하세요.",ui::Type::caption,colors.muted);
        return;
    }
    text(x,237,end,L"새 판정  " + count_label(data.pending) + L" / 100건",ui::Type::strong,colors.accent);
    ui::fill(dc,c.rect(x,267,end,272),colors.line);
    if (data.pending) ui::fill(dc,c.rect(x,267,x+(end-x)*static_cast<int>(std::min(100u,data.pending))/100,272),colors.accent);
    text(x,279,end,L"새 판정이 100건 쌓이면 웹 확장이 PC 유휴 시간에 학습을 시도합니다.",ui::Type::caption,colors.muted);
    text(x,306,end,w.training ? L"학습 및 검증 중…" :
        data.last=="accepted" ? L"검증을 통과한 개인 모델을 적용했습니다." :
        data.last=="retained" ? L"검증 결과 기존 모델을 유지했습니다." :
        data.last=="more_data" ? L"서로 다른 광고와 정상 사례가 더 필요합니다." :
        data.total<100 ? L"수동 학습에는 광고와 정상 판정이 총 100건 이상 필요합니다." :
        L"검증 결과가 개선된 모델만 적용합니다.",ui::Type::caption,colors.muted);
}

void redraw_options(Window& w, bool populate) {
    if (!w.optionsWindow) return;
    const bool protect = w.page == Page::protection, filters = w.page == Page::filters, threats = w.page == Page::threats;
    const bool dns = w.page == Page::dns;
    const bool history = w.page == Page::history, ports = w.page == Page::ports;
    const bool allowlist = w.page == Page::allowlist;
    const bool startup = w.page == Page::startup;
    const bool apps=w.page==Page::apps;
    const bool appInspection = w.page == Page::appInspection;
    const bool requestExceptions = w.page == Page::requestExceptions;
    const bool requestLog = w.page == Page::requestLog;
    const bool youtube = w.page == Page::youtube;
    const bool ai = w.page == Page::ai;
    if (ai && populate) {
        w.analysis = guard::detection::snapshot(true);
        if (w.drawnPage != Page::ai) request_learning(w);
    }
    const bool inactive = w.data.protection == guard::ProtectionStatus::inactive;
    const auto inspection = w.modeValue;
    const auto previousPage = w.drawnPage;
    const auto& section = active_section(w);
    for (std::size_t i = 0; i < w.nav.size(); ++i) {
        check_control(w.nav[i], &sections[i] == &section);
        ui::set_tool_button_enabled(w.nav[i], !w.pending);
    }
    for (int i = 0; i < static_cast<int>(w.tabs.size()); ++i) {
        const bool visible = section.count > 1 && i < section.count;
        if (visible) {
            label(w.tabs[i], tabNames[static_cast<std::size_t>(section.pages[i])]);
            check_control(w.tabs[i], current_view(w) == section.pages[i]);
            ui::set_tool_button_enabled(w.tabs[i], !w.pending);
        }
        show_controls({w.tabs[i]}, visible);
    }
    label(w.pageTitle, section.title);
    show_controls({w.youtubeAds, w.hideShorts, w.youtubeNote}, youtube);
    if (youtube) {
        check_control(w.youtubeAds, w.data.network.youtube.ads);
        check_control(w.hideShorts, w.data.network.youtube.hideShorts);
        ui::set_tool_button_enabled(w.youtubeAds, !w.pending);
        ui::set_tool_button_enabled(w.hideShorts, !w.pending);
    }
    label(w.pageHelp, youtube ? L"설정을 변경한 뒤 열려 있는 YouTube 페이지를 새로고침하세요." :
        ai ? L"웹 확장에서 광고와 정상을 표시하면 이 PC에 학습 사례가 쌓입니다." :
        protect ? L"HTTPS 검사 설정은 보호를 다시 켜면 적용됩니다." :
        filters ? L"광고 필터를 구독합니다. 갱신 실패 시 기존 규칙을 유지합니다." :
        threats ? L"피싱 및 악성코드 사이트를 차단할 목록을 선택합니다." :
        dns ? L"Guard의 HTTPS 검사에만 사용할 암호화 DNS 서버입니다." :
        history ? (w.viewingExceptions ? L"더블클릭으로 편집 · Ctrl+C로 복사 · *.는 하위 도메인 포함" :
                   L"항목을 선택하면 차단이나 접속 실패 원인을 확인할 수 있습니다.") :
        ports ? L"앱별 수신 포트를 확인합니다. 차단 변경 시 관리자 승인이 필요합니다." :
        allowlist ? L"전체 사이트 검사 시 이 목록의 도메인은 HTTPS 검사를 건너뜁니다." :
        apps ? L"실행 파일을 선택하세요. 기본 보호를 적용하면 앱별 정책이 해제됩니다." :
        appInspection ? L"지정한 앱과 주소만 HTTPS 검사에서 제외하며 도메인 차단은 유지합니다." :
        requestExceptions ? L"일치하는 주소를 구독 광고 필터에서만 제외합니다." :
        requestLog ? traffic_summary() :
        L"통신 분석은 보호 중 앱과 도메인별 통계를 메모리에 보관합니다.");
    show_controls({w.modeLabel, w.mode}, protect);
    label(w.mode, modeNames[inspection]);
    enable_control(w.mode, !w.pending);
    for (std::size_t i = 0; i < w.formEdit.size(); ++i) {
        show_controls({w.formLabel[i], w.formEdit[i]}, protect && (i == 0 || inspection == 2));
        if (((GetWindowLongPtrW(w.formEdit[i], GWL_STYLE) & ES_READONLY) != 0) != w.pending) {
            SendMessageW(w.formEdit[i], EM_SETREADONLY, w.pending, 0);
        }
    }
    const bool manageCertificate = protect && inspection > 0 && inactive;
    const bool hasCertificate = !w.data.preferences.protection.certificate.empty();
    show_controls({w.issue}, manageCertificate);
    show_controls({w.trust}, manageCertificate && hasCertificate && !w.data.certificateTrusted);
    show_controls({w.revoke}, manageCertificate && hasCertificate);
    show_controls({w.certTitle, w.certDetail}, protect && inspection > 0);
    show_controls({w.save}, protect);
    show_controls({w.entries}, filters || threats || dns || history || allowlist || apps || appInspection || requestExceptions || requestLog);
    show_controls({w.aiToggle,w.aiTrain,w.aiRefresh,w.extensionFolder},ai);
    if (ai) {
        check_control(w.aiToggle,w.analysis.enabled);
        ui::set_tool_button_enabled(w.aiToggle,!w.pending && (w.analysis.installed || w.analysis.enabled));
        enable_control(w.aiTrain,!w.pending && w.analysis.installed && !w.readingLearning && w.learning.valid && w.learning.total>=100);
        enable_control(w.aiRefresh,!w.pending && !w.readingLearning);
        enable_control(w.extensionFolder,w.analysis.installed);
        label(w.aiTrain,w.training ? L"학습 중…" : L"지금 학습");
    }
    show_controls({w.logDetails,w.logAdd,w.acceleration,w.clearCache}, requestLog);
    if (requestLog) {
        ui::set_tool_button_enabled(w.acceleration,!w.pending);
        enable_control(w.clearCache,!w.pending && w.data.network.acceleration);
        check_control(w.acceleration,w.data.network.acceleration);
    }
    show_controls({w.requestAddress, w.addRequestRule, w.removeRequestRule}, requestExceptions);
    show_controls({w.inspectionHost,w.addAppException,w.removeAppException},appInspection);
    show_controls({w.inspectionApp,w.browseApp},appInspection || apps);
    show_controls({w.appMode,w.applyMode},apps);
    if (apps) {
        label(w.appMode,policyNames[w.chosenMode]);
        for (auto h:{w.appMode,w.applyMode,w.inspectionApp,w.browseApp}) enable_control(h,!w.pending);
    }
    show_controls({w.defaultAllowlist, w.inspectDomain}, allowlist);
    check_control(w.defaultAllowlist, w.data.network.defaultAllowedSites);
    ui::set_tool_button_enabled(w.defaultAllowlist, !w.pending);
    show_controls({w.automaticProtection, w.windowsStartup, w.activity,w.notices,w.telemetry,w.themeLabel}, startup);
    check_control(w.activity,w.data.network.activity!=0);
    check_control(w.notices,w.data.network.activity==2);
    check_control(w.telemetry,w.data.network.telemetry);
    ui::set_tool_button_enabled(w.activity,!w.pending);
    ui::set_tool_button_enabled(w.notices,!w.pending && w.data.network.activity!=0);
    ui::set_tool_button_enabled(w.telemetry,!w.pending);
    check_control(w.automaticProtection, w.data.automaticProtection);
    check_control(w.windowsStartup, w.data.windowsStartup.value_or(false));
    ui::set_tool_button_enabled(w.automaticProtection, !w.pending);
    ui::set_tool_button_enabled(w.windowsStartup, !w.pending && w.data.windowsStartup.has_value());
    show_controls({w.address, w.add, w.remove, w.reset}, filters || threats || dns);
    show_controls({w.allowHost, w.compatibility, w.historyRefresh}, history && !w.viewingExceptions);
    show_controls({w.exceptionDomain, w.allowDomain}, history && w.viewingExceptions);
    if (!history) show_controls({w.cancelException, w.revokeHost}, false);
    enable_control(w.exceptionDomain, !w.pending);
    show_controls({w.portEntries, w.portSwitch, w.portRefresh, w.portPath}, ports);
    const auto port = ports ? selected_port(w) : nullptr;
    if (ports) {
        const bool canChange = port && !port->path.empty() && w.ports.data.rulesReadable &&
            (port->blocked || (port->external && w.ports.data.policyApplies));
        check_control(w.portSwitch, port && port->blocked);
        ui::set_tool_button_enabled(w.portSwitch, !w.pending && !w.portsReading && canChange);
        enable_control(w.portRefresh, !w.pending && !w.portsReading);
        enable_control(w.portEntries, !w.pending);
        label(w.portPath, port && !port->path.empty() ? port->path : L"");
    }
    show_controls({w.update, w.catalog}, filters || threats);
    show_controls({w.detectors, w.kakaoBannerButton}, filters);
    check_control(w.detectors, w.data.network.defuseDetectors);
    check_control(w.kakaoBannerButton, w.kakaoBanner.enabled());
    ui::set_tool_button_enabled(w.detectors, !w.pending);
    ui::set_tool_button_enabled(w.kakaoBannerButton, !w.pending);
    show_controls({w.test, w.use}, dns);
    for (std::size_t i = 0; i < w.themes.size(); ++i) {
        auto item = w.themes[i];
        show_controls({item}, startup);
        check_control(item, i == static_cast<std::size_t>(w.data.preferences.theme));
        ui::set_tool_button_enabled(item, !w.pending);
    }
    if (populate && (filters || threats || dns || history || allowlist || apps || appInspection || requestExceptions || requestLog))
        populate_entries(w, dns, history);
    watch_request_log(w, IsWindowVisible(w.optionsWindow) != FALSE);
    if (requestLog) update_request_log_details(w);
    if (allowlist) {
        update_allowlist_button(w);
        if (populate) InvalidateRect(w.entries, nullptr, FALSE);
    }
    if (appInspection) {
        for (auto control : {w.inspectionHost, w.inspectionApp, w.browseApp, w.addAppException}) enable_control(control, !w.pending);
        enable_control(w.removeAppException, !w.pending && selected_app_exception(w));
    }
    const auto selected = selected_entry(w);
    if (requestExceptions) {
        enable_control(w.requestAddress, !w.pending);
        enable_control(w.addRequestRule, !w.pending);
        enable_control(w.removeRequestRule, !w.pending && !selected.empty());
    }
    for (auto item : {w.entries, w.address, w.add, w.reset, w.update, w.catalog, w.save}) enable_control(item, !w.pending);
    enable_control(w.test, !w.pending && !w.dnsTesting);
    enable_control(w.remove, !w.pending && !selected.empty());
    enable_control(w.use, !w.pending && !selected.empty() && selected != w.data.network.activeResolver);
    if (history) update_history_buttons(w);
    enable_control(w.historyRefresh, !w.pending);
    enable_control(w.issue, !w.pending && inactive);
    enable_control(w.trust, !w.pending && inactive && !w.data.preferences.protection.certificate.empty() && !w.data.certificateTrusted);
    enable_control(w.revoke, !w.pending && inactive && !w.data.preferences.protection.certificate.empty());
    label(w.certTitle, L"HTTPS 검사 인증서");
    switch (w.data.protection) {
        case guard::ProtectionStatus::active:
            label(w.certDetail, L"인증서를 관리하려면 메인 화면의 광고 차단을 끄세요.");
            break;
        case guard::ProtectionStatus::recoveryRequired:
            label(w.certDetail, L"메인 화면에서 프록시 복구를 먼저 실행하세요.");
            break;
        case guard::ProtectionStatus::unavailable:
            label(w.certDetail, L"보호 상태를 확인할 수 없습니다. 메인 화면에서 새로 고침하세요.");
            break;
        case guard::ProtectionStatus::inactive:
            label(w.certDetail, w.data.certificateTrusted ? L"신뢰됨 · 기존 인증서를 사용합니다." :
                w.data.preferences.protection.certificate.empty() ? L"인증서를 준비한 뒤 Windows에서 신뢰하세요." :
                L"Windows에서 인증서를 신뢰해야 HTTPS 검사가 적용됩니다.");
            break;
    }
    std::wstring status = w.pending ? L"처리 중…" : dns && w.dnsTesting ? L"DNS 연결을 확인하는 중…" : ports ?
        (w.portsReading ? L"앱 포트를 조회하는 중…" : w.ports.message) : w.data.message;
    if (status.empty()) {
        if (protect) status = w.data.certificateTrusted ? L"HTTPS 검사 인증서가 신뢰되었습니다." :
            w.data.preferences.protection.certificate.empty() ? L"HTTPS 검사 인증서가 없습니다." : L"인증서 신뢰가 필요합니다.";
        if (filters) status = w.data.filtersFresh ? L"목록을 최신 상태로 사용하고 있습니다." : L"목록을 갱신할 수 있습니다.";
        if (filters && w.kakaoBannerFailed) status = L"카카오톡 배너를 감시할 수 없습니다.";
        if (threats) status = w.data.network.threats.empty() ? L"구독 중인 위험 사이트 목록이 없습니다." :
            L"적용된 위험 사이트 규칙  ·  " + count_label(w.data.threats) + L"개";
        if (dns) status = L"현재 선택: " + display_name(w.data.network.activeResolver);
        if (history) status = history_status(w);
        if (allowlist) status = count_label(guard::default_allowed_sites().size()) + L"개 도메인 · " +
            (w.data.network.defaultAllowedSites ? L"켜짐" : L"꺼짐");
        if (startup && !w.data.windowsStartup.has_value()) status = L"Windows 자동 실행 설정을 읽지 못했습니다.";
        if (ports) {
            if (!w.ports.data.rulesReadable) status = L"Windows 방화벽 규칙을 읽을 수 없습니다.";
            else if (!w.ports.data.policyApplies) status = L"현재 Windows 방화벽 설정에서는 로컬 차단 규칙이 적용되지 않을 수 있습니다.";
            else if (!w.ports.data.endpointsReadable) status = L"일부 포트 정보를 읽을 수 없습니다.";
            else status = count_label(w.ports.data.entries.size()) + L"개 · Windows 및 Microsoft로 확인된 프로세스는 숨겼습니다.";
        }
    }
    if(ai && !w.pending && w.data.message.empty()) {
        using guard::detection::Status;
        const auto& a=w.analysis;
        status=!a.installed ? L"AI 모듈이 없습니다. FW3 Guard 설치를 복구하세요." :
            !a.enabled ? L"AI 광고 탐지 꺼짐" :
            a.status==Status::starting ? L"AI 모델을 확인하고 있습니다." :
            a.status==Status::failed ? L"AI 모델을 사용할 수 없습니다. 기본 차단은 계속 작동합니다." :
            a.status==Status::stopped ? L"보호를 켠 뒤 새로 고침하세요." :
            std::wstring(a.cpu ? L"CPU · 분석 " : L"Intel NPU · 분석 ")+std::to_wstring(a.scans)+L"건 · 중복 생략 "+std::to_wstring(a.hits)+L"건";
    }
    if (apps && !w.pending && w.data.message.empty()) status=policyInfo[w.chosenMode];
    label(w.optionState, status);
    if (previousPage != w.page || (protect && (w.drawnMode != inspection ||
        w.drawnCertificateTrusted != w.data.certificateTrusted))) layout_options(w);
    w.drawnPage = w.page;
    w.drawnMode = inspection;
    w.drawnCertificateTrusted = w.data.certificateTrusted;
}

void render(Window& w, bool populate) {
    const auto state = w.data.protection;
    const bool active = state == guard::ProtectionStatus::active;
    const bool recovery = state == guard::ProtectionStatus::recoveryRequired;
    const bool unavailable = state == guard::ProtectionStatus::unavailable;
    if (!w.watching && w.loaded && !unavailable && state != guard::ProtectionStatus::inactive) {
        w.watching = SetTimer(w.main, watchTimer, 4000, nullptr) != 0;
    } else if (w.watching && state == guard::ProtectionStatus::inactive) {
        KillTimer(w.main, watchTimer);
        w.watching = false;
    }
    update_tray(w);
    check_control(w.dpiButton, w.data.network.dpiProtection);
    ui::set_tool_button_enabled(w.dpiButton, w.loaded && !w.pending);
    check_control(w.switchButton, active);
    label(w.switchButton, recovery ? L"프록시 복구" : L"광고 차단");
    ui::set_tool_button_enabled(w.switchButton, w.loaded && !w.pending && !unavailable);
    ui::set_tool_button_enabled(w.refreshButton, !w.pending);
    ui::set_tool_button_enabled(w.optionsButton, w.loaded && !w.pending);
    enable_control(w.listsShortcut, w.loaded && !w.pending);
    enable_control(w.dnsShortcut, w.loaded && !w.pending);
    label(w.state, !w.loaded ? L"보호 상태 확인 중" : status_label(state));
    label(w.description, active ? L"Windows 프록시를 사용하는 앱에 광고 차단을 적용합니다." :
        recovery ? L"스위치를 눌러 Windows 프록시 설정을 복구하세요." :
        L"광고 차단 스위치로 보호를 켤 수 있습니다.");
    label(w.listsShortcut, L"필터 목록  ·  " + std::to_wstring(w.data.network.filters.size()));
    label(w.dnsShortcut, L"DNS  ·  " + display_name(w.data.network.activeResolver));
    label(w.feedback, w.pending ? L"처리 중…" : w.data.message.empty() && w.loaded ?
        L"구독 규칙  ·  도메인 " + count_label(w.data.hosts) + L"개  ·  요소 "
            + count_label(w.data.elements) + L"개" : w.data.message);
    if (w.drawnProtection != state) {
        w.drawnProtection = state;
        InvalidateRect(w.main, nullptr, FALSE);
    }
    redraw_options(w, populate);
}

void work(Window& w, std::function<std::wstring()> action, bool appLaunch = false) {
    if (w.pending) return;
    ++w.historyRequest;
    w.historyReading = false;
    w.pending = true;
    render(w, false);
    try {
        std::thread([handle = w.main, action = std::move(action), appLaunch] {
            auto result = std::make_unique<Snapshot>();
            std::wstring message;
            try { message = action(); }
            catch (const std::exception&) { message = L"작업을 완료하지 못했습니다."; }
            try { *result = read_snapshot(std::move(message), appLaunch); }
            catch (const std::exception&) { result->message = L"상태를 읽을 수 없습니다."; }
            if (PostMessageW(handle, completed, 0, reinterpret_cast<LPARAM>(result.get()))) result.release();
        }).detach();
    } catch (const std::system_error&) {
        w.pending = false;
        w.exitAfterStop = false;
        w.data.message = L"작업을 시작하지 못했습니다.";
        render(w, false);
    }
}

void refresh_history(Window& w) {
    if (w.historyReading) return;
    w.historyReading = true;
    const auto request = ++w.historyRequest;
    try {
        std::thread([handle = w.main, request] {
            auto result = std::make_unique<HistoryUpdate>();
            try {
                result->exceptions = guard::quick_exceptions();
                result->recent = guard::recent_blocks();
            } catch (const std::exception&) {}
            if (PostMessageW(handle, historyCompleted, request, reinterpret_cast<LPARAM>(result.get()))) result.release();
        }).detach();
    } catch (const std::system_error&) {
        w.historyReading = false;
        if (w.optionsWindow) label(w.optionState, L"차단 내역을 조회하지 못했습니다.");
    }
}

void apply_history(Window& w, std::vector<guard::BlockEntry> recent, const std::vector<std::string>* exceptions = nullptr) {
    const bool exceptionsChanged = exceptions && *exceptions != w.data.exceptions;
    const bool recentChanged = recent != w.data.recent;
    if (!recentChanged && !exceptionsChanged) return;
    const bool rowsChanged = w.viewingExceptions ? exceptionsChanged :
        !std::ranges::equal(recent, w.data.recent, std::ranges::equal_to{}, history_row_identity, history_row_identity);
    w.data.recent = std::move(recent);
    if (exceptionsChanged) {
        w.data.exceptions = *exceptions;
        if (!w.editingException.empty() && std::ranges::find(w.data.exceptions, w.editingException) == w.data.exceptions.end()) {
            clear_exception_edit(w);
        }
    }
    if (!w.viewingExceptions || exceptionsChanged) update_history_view(w, rowsChanged);
}

std::wstring port_feedback(guard::PortResult result, bool block) {
    switch (result) {
        case guard::PortResult::ok: return block ? L"선택한 앱과 포트에 수신 차단 규칙을 켰습니다." : L"FW3 Guard의 수신 차단 규칙을 해제했습니다.";
        case guard::PortResult::cancelled: return L"관리자 승인이 취소되었습니다.";
        case guard::PortResult::adminRequired: return L"방화벽 규칙을 변경하려면 관리자 승인이 필요합니다.";
        case guard::PortResult::policyOverride: return L"현재 Windows 방화벽 설정에서는 로컬 차단 규칙을 적용할 수 없습니다.";
        case guard::PortResult::stale: return L"앱이 해당 포트를 닫았거나 수신 주소가 바뀌었습니다.";
        case guard::PortResult::conflict: return L"이름이 겹치는 Windows 방화벽 규칙이 있습니다.";
        default: return L"Windows 방화벽 규칙을 변경하지 못했습니다.";
    }
}

void work_ports(Window& w, std::optional<guard::AppPort> selected = {}) {
    if (w.pending || w.portsReading) return;
    const bool changesRule = selected.has_value();
    if (changesRule) {
        w.pending = true;
        render(w, false);
    } else {
        w.portsReading = true;
        redraw_options(w, false);
        if (w.ports.data.entries.empty()) InvalidateRect(w.portEntries, nullptr, TRUE);
    }
    try {
        std::thread([main = w.main, owner = w.optionsWindow, selected = std::move(selected)] {
            auto result = std::make_unique<PortUpdate>();
            result->changesRule = selected.has_value();
            try {
                if (selected) result->message = port_feedback(guard::prompt_app_port_block(owner, *selected, !selected->blocked), !selected->blocked);
                result->data = guard::read_app_ports();
            } catch (const std::exception&) { result->message = L"앱 포트 상태를 읽을 수 없습니다."; }
            if (PostMessageW(main, portsCompleted, 0, reinterpret_cast<LPARAM>(result.get()))) result.release();
        }).detach();
    } catch (const std::system_error&) {
        if (changesRule) w.pending = false;
        else w.portsReading = false;
        w.ports.message = L"포트 조회를 시작하지 못했습니다.";
        if (changesRule) render(w, false);
        else redraw_options(w, false);
    }
}

void show_ports(Window& w, PortUpdate update) {
    const auto previous = w.optionsWindow ? selected_port(w) : nullptr;
    int chosen = 0;
    for (std::size_t i = 0; previous && i < update.data.entries.size(); ++i) {
        const auto& row = update.data.entries[i];
        if (row.protocol == previous->protocol && row.port == previous->port && row.path == previous->path &&
            (!row.path.empty() || row.pids == previous->pids)) {
            chosen = static_cast<int>(i);
            break;
        }
    }
    w.ports = std::move(update);
    if (!w.optionsWindow) return;
    const bool visible = (GetWindowLongPtrW(w.portEntries, GWL_STYLE) & WS_VISIBLE) != 0;
    if (visible) SendMessageW(w.portEntries, WM_SETREDRAW, FALSE, 0);
    SendMessageW(w.portEntries, LB_RESETCONTENT, 0, 0);
    for (const auto& row : w.ports.data.entries) {
        const auto label = port_name(row) + L" · " + port_number(row);
        SendMessageW(w.portEntries, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
    if (!w.ports.data.entries.empty()) SendMessageW(w.portEntries, LB_SETCURSEL, chosen, 0);
    if (visible) {
        SendMessageW(w.portEntries, WM_SETREDRAW, TRUE, 0);
        RedrawWindow(w.portEntries, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME);
    }
}

void show_form(Window& w) {
    const auto& p = w.data.preferences.protection;
    label(w.formEdit[0], wide(p.allowedHosts));
    w.modeValue = p.inspectHost.empty() ? 0 : p.inspectHost == "*" ? 1 : 2;
    label(w.formEdit[1], p.inspectHost == "*" ? L"" : wide(p.inspectHost));
    label(w.formEdit[2], wide(p.pathPrefix));
}

bool valid_protection(const guard::ProtectionSettings& value) {
    const auto host = guard::normalize_host(value.inspectHost);
    if ((!host.empty() && host != "*" && !guard::valid_hostname(host)) ||
        (!value.pathPrefix.empty() && (host.empty() || host == "*" || !value.pathPrefix.starts_with('/') ||
                                      value.pathPrefix.find_first_of("?# \t") != value.pathPrefix.npos))) return false;
    auto allowed = std::string_view(value.allowedHosts);
    while (!allowed.empty()) {
        const auto comma = allowed.find(',');
        auto name = allowed.substr(0, comma);
        const auto first = name.find_first_not_of(' ');
        if (first == name.npos || !guard::valid_hostname(guard::normalize_host(
            name.substr(first, name.find_last_not_of(' ') - first + 1)))) return false;
        if (comma == allowed.npos) break;
        allowed.remove_prefix(comma + 1);
    }
    return true;
}

std::wstring modify_list(guard::NetworkList list, guard::NetworkChange change, const std::string& url) {
    const auto result = list != guard::NetworkList::dns ? guard::change_filter_subscriptions(list, change, url) :
        guard::change_network_settings(list, change, url);
    switch (result) {
        case guard::NetworkResult::invalid: return L"경로를 포함한 HTTPS 주소 또는 지원되는 필터 목록을 입력하세요.";
        case guard::NetworkResult::duplicate: return L"이미 추가된 주소입니다.";
        case guard::NetworkResult::missing: return L"목록에서 항목을 선택하세요.";
        case guard::NetworkResult::limit: return L"목록 한도에 도달했거나 사용할 DNS 서버가 하나뿐입니다.";
        case guard::NetworkResult::saveFailed: return L"설정을 저장하지 못했습니다.";
        case guard::NetworkResult::unreachable: return list != guard::NetworkList::dns ?
            L"필터 목록에 연결하지 못했습니다. 이전 목록을 사용합니다." :
            L"DNS 연결 확인에 실패했습니다. 이전 서버를 사용합니다.";
        case guard::NetworkResult::tooLarge: return L"선택한 필터가 브라우저의 프록시 규칙 용량을 초과합니다.";
        case guard::NetworkResult::cacheFailed: return L"목록을 저장했습니다. 규칙 갱신에 실패해 이전 규칙을 사용합니다.";
        case guard::NetworkResult::ok: break;
    }
    guard::notify_filter_cache();
    return list != guard::NetworkList::dns ? L"구독 목록을 적용했습니다." : L"DNS 설정을 저장했습니다.";
}

std::string choose_exception_domain(Window& w, std::string_view host) {
    std::vector<std::string_view> domains;
    while (host.find('.') != host.npos) {
        domains.push_back(host);
        host.remove_prefix(host.find('.') + 1);
    }
    if (domains.empty()) return {};
    const auto menu = CreatePopupMenu();
    if (!menu) return {};
    for (std::size_t i = 0; i < domains.size(); ++i) {
        const auto caption = wide(domains[i]) + L" 및 하위 도메인";
        AppendMenuW(menu, MF_STRING, i + 1, caption.c_str());
    }
    RECT box{};
    GetWindowRect(w.allowHost, &box);
    const auto chosen = ui::track_popup_menu(w.optionsUi, menu, TPM_RETURNCMD | TPM_LEFTALIGN,
        box.left, box.bottom, w.optionsWindow, {}, w.allowHost);
    DestroyMenu(menu);
    return chosen && chosen <= domains.size() ? std::string(domains[chosen - 1]) : std::string{};
}

void option_command(Window& w, int id) {
    if (w.pending) return;
    if (w.page == Page::ai && id == webExtension) {
        const auto folder=guard::detection::extension_folder();
        if (folder.empty()) { label(w.optionState, L"확장 폴더가 없습니다. FW3 Guard 설치를 복구하세요."); return; }
        SHELLEXECUTEINFOW request{sizeof(request)};
        request.hwnd=w.optionsWindow;
        request.fMask=SEE_MASK_ASYNCOK | SEE_MASK_FLAG_NO_UI;
        request.lpFile=folder.c_str();
        request.nShow=SW_SHOWNORMAL;
        w.data.message=ShellExecuteExW(&request) ?
            L"Chrome 또는 Edge의 확장 관리에서 개발자 모드를 켜고 압축 해제된 확장으로 이 폴더를 선택하세요." :
            L"웹 확장 폴더를 열 수 없습니다.";
        label(w.optionState,w.data.message);
        return;
    }
    if (w.page==Page::ai && (id==refreshAI || id==trainAI)) {
        if (id==trainAI && (!w.learning.valid || w.learning.total<100)) return;
        w.data.message.clear();
        w.analysis=guard::detection::snapshot(true);
        request_learning(w,id==trainAI);
        redraw_options(w,false);
        InvalidateRect(w.optionsWindow,nullptr,FALSE);
        return;
    }
    if (w.page==Page::ai && id==toggleAI) {
        work(w,[on=!w.analysis.enabled]{return guard::detection::enable(on)?L"":L"AI 설정을 저장할 수 없습니다.";});
        return;
    }
    if (id == toggleKakaoBanner && w.page == Page::filters) {
        work(w, [enable = !w.kakaoBanner.enabled()]() -> std::wstring {
            return guard::set_kakao_banner_enabled(enable) ? L"" : L"카카오톡 배너 설정을 저장할 수 없습니다.";
        });
        return;
    }
    if (id == addLogException && w.page == Page::requestLog) {
        const auto selected = selected_request(w);
        if (!selected) return;
        if (log_has_path_exception(*selected)) {
            work(w, [url = request_address(*selected)] {
                if (guard::change_request_inspection_exception(url, true) != guard::NetworkResult::ok) return L"URL 예외를 저장하지 못했습니다.";
                guard::notify_filter_cache();
                return L"URL 예외를 추가했습니다.";
            });
        } else if (log_has_host_exception(*selected)) {
            const auto host = selected->host;
            const auto message = wide(host) + L"의 광고 차단과 HTTPS 검사를 예외로 둘까요?";
            if (MessageBoxW(w.optionsWindow, message.c_str(), L"호스트 예외 추가", MB_YESNO | MB_ICONQUESTION) != IDYES) return;
            work(w, [host] {
                if (!guard::set_quick_exception(host, true)) return L"호스트 예외를 저장하지 못했습니다.";
                guard::notify_filter_cache();
                return L"호스트 예외를 추가했습니다.";
            });
        }
        return;
    }
    if (id == addRequestException || id == removeRequestException) {
        const bool add = id == addRequestException;
        std::string url;
        try { url = add ? text(w.requestAddress) : selected_entry(w); }
        catch (const std::invalid_argument&) { label(w.optionState, L"주소는 영문 또는 URL 인코딩으로 입력하세요."); return; }
        work(w, [url = std::move(url), add] {
            const auto result = guard::change_request_inspection_exception(url, add);
            if (result == guard::NetworkResult::invalid) return L"쿼리 문자열이나 # 표시를 뺀 HTTP 또는 HTTPS 주소와 경로를 입력하세요.";
            if (result == guard::NetworkResult::limit) return L"URL 예외 수가 한도에 도달했습니다.";
            if (result != guard::NetworkResult::ok) return L"URL 예외를 저장하지 못했습니다.";
            guard::notify_filter_cache();
            return L"";
        });
        return;
    }
    if (w.page == Page::youtube && (id == toggleYouTubeAds || id == toggleHideShorts)) {
        const bool ads = id == toggleYouTubeAds;
        const bool on = !(ads ? w.data.network.youtube.ads : w.data.network.youtube.hideShorts);
        work(w, [ads, on] {
            if (!guard::set_youtube_option(ads ? guard::YouTubeSetting::ads : guard::YouTubeSetting::hideShorts, on))
                return L"YouTube 설정을 저장하지 못했습니다.";
            guard::notify_filter_cache();
            return L"설정을 저장했습니다. YouTube 페이지를 새로고침하세요.";
        });
        return;
    }
    if (w.page==Page::requestLog && (id==toggleAcceleration || id==clearFilteredCache)) {
        work(w,[id,on=!w.data.network.acceleration] {
            if (id==toggleAcceleration && !guard::set_acceleration(on)) return L"가속 설정 저장 실패";
            guard::notify_filter_cache();
            return id==clearFilteredCache ? L"필터 캐시 초기화를 요청했습니다." :
                on ? L"웹 가속을 켰습니다." : L"웹 가속을 껐습니다.";
        });
        return;
    }
    if (id == toggleCompatibility && w.page == Page::history) {
        work(w, [on = !w.data.network.autoCompatibility] {
            if (!guard::set_auto_compatibility(on)) return L"자동 호환 설정을 저장하지 못했습니다.";
            guard::notify_filter_cache();
            return on ? L"새 연결에 자동 호환을 적용합니다." : L"자동 호환을 끄고 임시 연결 설정을 지웠습니다.";
        });
        return;
    }
    if (id == appInspectionFromHistory && w.page == Page::history) {
        const auto entry = selected_app_failure(w);
        if (!entry) return;
        label(w.inspectionHost, wide(entry->host));
        label(w.inspectionApp, entry->executable);
        w.page = Page::appInspection;
        w.data.message.clear();
        redraw_options(w, true);
        SetFocus(w.addAppException);
        return;
    }
    if (w.page==Page::apps && id==choosePolicy) {
        const auto menu=CreatePopupMenu();
        if (!menu) return;
        for (unsigned i=0;i<policyNames.size();++i)
            AppendMenuW(menu,MF_STRING|(i==w.chosenMode?MF_CHECKED:0),i+1,policyNames[i]);
        RECT box{};
        GetWindowRect(w.appMode,&box);
        const auto selection=ui::track_popup_menu(w.optionsUi,menu,TPM_RETURNCMD|TPM_LEFTALIGN,
            box.left,box.bottom,w.optionsWindow,{},w.appMode);
        DestroyMenu(menu);
        if (selection && selection<=policyNames.size()) {
            w.chosenMode=selection-1;
            label(w.appMode,policyNames[w.chosenMode]);
            label(w.optionState,policyInfo[w.chosenMode]);
        }
        return;
    }
    if (w.page==Page::apps && id==savePolicy) {
        std::array<wchar_t,513> file{};
        GetWindowTextW(w.inspectionApp,file.data(),static_cast<int>(file.size()));
        work(w,[file,owner=w.optionsWindow,mode=static_cast<guard::AppMode>(w.chosenMode)]()->std::wstring {
            const auto result=guard::apply_app_mode(owner,file.data(),mode);
            if (result==guard::PortResult::invalid) return L"실행 파일의 전체 경로를 입력하세요.";
            if (result!=guard::PortResult::ok) return port_feedback(result,mode==guard::AppMode::blocked);
            guard::notify_filter_cache();
            return mode==guard::AppMode::blocked ? L"방화벽 송수신 차단을 적용했습니다." : L"새 연결부터 앱별 정책을 적용합니다.";
        });
        return;
    }
    if (id == browseInspectionApp) {
        std::array<wchar_t, 513> path{};
        OPENFILENAMEW request{sizeof(OPENFILENAMEW)};
        request.hwndOwner = w.optionsWindow;
        request.lpstrFilter = L"Windows 실행 파일 (*.exe)\0*.exe\0";
        request.lpstrFile = path.data();
        request.nMaxFile = static_cast<DWORD>(path.size());
        request.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_EXPLORER;
        if (GetOpenFileNameW(&request)) {
            label(w.inspectionApp,path.data());
            if (w.page==Page::apps) {
                w.chosenMode=static_cast<unsigned>(guard::app_mode(w.data.network.apps,path.data()));
                label(w.appMode,policyNames[w.chosenMode]);
                label(w.optionState,policyInfo[w.chosenMode]);
            }
        }
        return;
    }
    if (id == addAppInspectionException || id == removeAppInspectionException) {
        const bool add = id == addAppInspectionException;
        guard::AppInspectionException rule;
        if (add) {
            std::array<wchar_t, 513> path{};
            GetWindowTextW(w.inspectionApp, path.data(), static_cast<int>(path.size()));
            try { rule = {text(w.inspectionHost), path.data()}; }
            catch (const std::invalid_argument&) { label(w.optionState, L"도메인은 영문 주소로 입력하세요."); return; }
        } else {
            const auto selected = selected_app_exception(w);
            if (!selected) return;
            rule = *selected;
        }
        work(w, [rule = std::move(rule), add] {
            const auto result = guard::change_app_inspection_exception(rule.host, rule.executable, add);
            if (result == guard::NetworkResult::invalid) return L"호스트 또는 *.도메인과 .exe의 전체 경로를 입력하세요.";
            if (result == guard::NetworkResult::limit) return L"앱별 HTTPS 예외 수가 한도에 도달했습니다.";
            if (result != guard::NetworkResult::ok) return L"앱별 HTTPS 예외를 저장하지 못했습니다.";
            guard::notify_filter_cache();
            return L"";
        });
        return;
    }
    if (id == toggleDomainInspection && w.page == Page::allowlist) {
        const auto domain = selected_entry(w);
        if (domain.empty()) return;
        const bool inspect = !inspects_domain(w, domain);
        work(w, [domain, inspect] {
            const auto result = guard::set_domain_inspection(domain, inspect);
            if (result == guard::NetworkResult::limit) return L"검사를 따로 설정할 수 있는 도메인 수가 한도에 도달했습니다.";
            if (result != guard::NetworkResult::ok) return L"도메인의 검사 설정을 저장하지 못했습니다.";
            guard::notify_filter_cache();
            return L"";
        });
        return;
    }
    if (id==toggleActivity || id==toggleNotices || id==toggleTelemetry) {
        auto mode=w.data.network.activity;
        auto enabled=!w.data.network.telemetry;
        work(w,[id,mode,enabled] {
            const bool ok=id==toggleTelemetry ? guard::set_telemetry(enabled) :
                guard::set_activity(id==toggleActivity ? (mode?0:1) : (mode==2?1:2));
            if (!ok) return L"통신 분석 설정을 저장하지 못했습니다.";
            guard::notify_activity();
            return L"";
        });
        return;
    }
    if (id == toggleAutomaticProtection) {
        const bool enabled = !w.data.automaticProtection;
        work(w, [enabled] {
            return guard::set_automatic_protection(enabled) ? L"" : L"광고 차단 자동 시작 설정을 저장하지 못했습니다.";
        });
        return;
    }
    if (id == toggleWindowsStartup && w.data.windowsStartup.has_value()) {
        const bool enabled = !*w.data.windowsStartup;
        work(w, [enabled] {
            return guard::set_windows_startup(enabled) ? L"" : L"Windows 자동 실행 설정을 저장하지 못했습니다.";
        });
        return;
    }
    if (id == toggleAllowlist) {
        const bool enabled = !w.data.network.defaultAllowedSites;
        work(w, [enabled] {
            if (!guard::set_default_allowed_sites(enabled)) return L"기본 허용 목록 설정을 저장하지 못했습니다.";
            guard::notify_filter_cache();
            return L"";
        });
        return;
    }
    if (id == detectorGuard) {
        const bool enabled = !w.data.network.defuseDetectors;
        work(w, [enabled] {
            if (!guard::set_adblock_detection_guard(enabled)) return L"감지 스크립트 설정을 저장하지 못했습니다.";
            guard::notify_filter_cache();
            return enabled ? L"알려진 광고 차단 감지 스크립트에 대응합니다." : L"감지 스크립트 대응을 껐습니다.";
        });
        return;
    }
    if (id == inspectionMode) {
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        for (std::size_t i = 0; i < modeNames.size(); ++i) {
            AppendMenuW(menu, MF_STRING | (i == w.modeValue ? MF_CHECKED : 0), i + 1, modeNames[i]);
        }
        RECT box{};
        GetWindowRect(w.mode, &box);
        const auto chosen = ui::track_popup_menu(w.optionsUi, menu, TPM_RETURNCMD | TPM_LEFTALIGN,
            box.left, box.bottom, w.optionsWindow, {}, w.mode);
        DestroyMenu(menu);
        if (chosen && chosen <= modeNames.size()) {
            w.modeValue = chosen - 1;
            redraw_options(w, false);
        }
        return;
    }
    if (id == filterCatalog) {
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        const auto lists = w.page == Page::threats ? guard::NetworkList::threats : guard::NetworkList::filters;
        const auto presets = w.page == Page::threats ? guard::threat_catalog() : guard::filter_catalog();
        const auto& subscriptions = w.page == Page::threats ? w.data.network.threats : w.data.network.filters;
        for (std::size_t i = 0; i < presets.size(); ++i) {
            const auto& preset = presets[i];
            const auto exists = std::ranges::find(subscriptions, preset.url) != subscriptions.end();
            auto caption = wide(preset.title) + L"  ·  " + std::wstring(preset.description);
            if (exists) caption += L"  (구독 중)";
            AppendMenuW(menu, MF_STRING | (exists ? MF_GRAYED : MF_ENABLED), i + 1, caption.c_str());
        }
        RECT box{};
        GetWindowRect(w.catalog, &box);
        const auto chosen = ui::track_popup_menu(w.optionsUi, menu, TPM_RETURNCMD | TPM_RIGHTALIGN,
            box.right, box.bottom, w.optionsWindow, {}, w.catalog);
        DestroyMenu(menu);
        if (chosen && chosen <= presets.size()) {
            const auto url = std::string(presets[chosen - 1].url);
            work(w, [lists, url] { return modify_list(lists, guard::NetworkChange::add, url); });
        }
        return;
    }
    if (id == exceptionMenu && w.page == Page::history && !w.viewingExceptions) {
        const auto host = selected_entry(w);
        if (host.empty()) return;
        const auto menu = CreatePopupMenu();
        if (!menu) return;
        if (!has_site_exception(w, host))
            AppendMenuW(menu, MF_STRING, addException, L"이 호스트만 제외");
        else if (std::ranges::find(w.data.exceptions, host) != w.data.exceptions.end())
            AppendMenuW(menu, MF_STRING, removeException, L"이 호스트 예외 해제");
        if (host.find('.') != host.npos)
            AppendMenuW(menu, MF_STRING, addDomainException, L"도메인 및 하위 도메인 제외…");
        if (selected_app_failure(w))
            AppendMenuW(menu, MF_STRING, appInspectionFromHistory, L"이 앱에서만 HTTPS 검사 제외…");
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING, showExceptions, L"사이트 예외 목록 열기");
        RECT box{};
        GetWindowRect(w.allowHost, &box);
        const auto chosen = ui::track_popup_menu(w.optionsUi, menu, TPM_RETURNCMD | TPM_LEFTALIGN,
            box.left, box.bottom, w.optionsWindow, {}, w.allowHost);
        DestroyMenu(menu);
        if (chosen && selected_entry(w) == host) option_command(w, static_cast<int>(chosen));
        return;
    }
    std::optional<Page> target;
    if (id >= navProtection && id <= navAI) target = static_cast<Page>(id - navProtection);
    else if (id >= sectionBase && id < sectionBase + static_cast<int>(sections.size())) {
        const auto& section = sections[id - sectionBase];
        if (&section == &active_section(w)) return;
        target = section.pages.front();
    } else if (id >= tabBase && id < tabBase + active_section(w).count)
        target = active_section(w).pages[id - tabBase];
    else if (id == showExceptions) target = w.viewingExceptions ? Page::history : Page::sites;
    if (target) {
        if (*target == Page::appearance) target = Page::startup;
        if (current_view(w) == *target) return;
        clear_exception_edit(w);
        w.viewingExceptions = *target == Page::sites;
        if (w.page==Page::apps || *target==Page::apps) {
            label(w.inspectionApp,L"");
            w.chosenMode=0;
        }
        w.page = w.viewingExceptions ? Page::history : *target;
        if (w.drawnPage == w.page) w.drawnPage.reset();
        w.data.message.clear();
        redraw_options(w, true);
        if (w.page == Page::history) refresh_history(w);
        if (w.page == Page::ports) work_ports(w);
        return;
    }
    if (id == refreshPorts) { work_ports(w); return; }
    if (id == togglePort) {
        if (const auto port = selected_port(w); port && IsWindowEnabled(w.portSwitch)) work_ports(w, *port);
        return;
    }
    if (id == refreshHistory) {
        w.data.message.clear();
        label(w.optionState, history_status(w));
        refresh_history(w);
        return;
    }
    if (id == cancelExceptionEdit) {
        clear_exception_edit(w);
        update_history_buttons(w);
        label(w.optionState, history_status(w));
        return;
    }
    if (id == addDomainException && !w.editingException.empty()) {
        std::string replacement;
        try { replacement = guard::normalize_host(text(w.exceptionDomain)); }
        catch (const std::invalid_argument&) {}
        const bool includesSubdomains = replacement.starts_with(guard::domainExceptionPrefix);
        auto host = std::string_view(replacement);
        if (includesSubdomains) host.remove_prefix(guard::domainExceptionPrefix.size());
        if (!guard::valid_hostname(host) || host.find('.') == host.npos || host.ends_with(".local")) {
            label(w.optionState, L"호스트 이름을 확인하세요. 하위 도메인까지 포함하려면 *.를 붙이세요.");
            return;
        }
        if (replacement == w.editingException) {
            clear_exception_edit(w);
            update_history_buttons(w);
            label(w.optionState, history_status(w));
            return;
        }
        if (includesSubdomains) {
            const auto prompt = wide(host) + L" 및 모든 하위 도메인의 차단과 HTTPS 검사를 건너뛸까요?";
            if (MessageBoxW(w.optionsWindow, prompt.c_str(), L"도메인 예외 변경", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
        }
        work(w, [previous = w.editingException, replacement = std::move(replacement)]() -> std::wstring {
            if (!guard::replace_quick_exception(previous, replacement)) {
                return L"예외를 변경하지 못했습니다. 같은 주소가 이미 등록되어 있는지 확인하세요.";
            }
            guard::notify_filter_cache();
            return wide(replacement) + L" 예외로 변경했습니다.";
        });
        return;
    }
    if (id == addException || id == removeException || id == addDomainException) {
        auto exception = selected_entry(w);
        const bool adding = id != removeException;
        if (id == addDomainException) {
            std::string domain;
            if (w.viewingExceptions) {
                try { domain = guard::normalize_host(text(w.exceptionDomain)); }
                catch (const std::invalid_argument&) {}
                if (domain.starts_with(guard::domainExceptionPrefix)) domain.erase(0, guard::domainExceptionPrefix.size());
                if (!guard::valid_hostname(domain) || domain.find('.') == domain.npos || domain.ends_with(".local")) {
                    label(w.optionState, L"도메인 이름을 입력하세요. 예: oaiusercontent.com");
                    return;
                }
            } else domain = choose_exception_domain(w, exception);
            if (domain.empty()) return;
            const auto prompt = wide(domain) + L" 및 모든 하위 도메인의 차단과 HTTPS 검사를 건너뛸까요?";
            if (MessageBoxW(w.optionsWindow, prompt.c_str(), L"도메인 예외 추가", MB_YESNO | MB_DEFBUTTON2 | MB_ICONQUESTION) != IDYES) return;
            exception = std::string(guard::domainExceptionPrefix) + domain;
        }
        if (exception.empty()) return;
        if (id == addException && std::ranges::any_of(w.data.recent, [&](const auto& entry) {
            return entry.host == exception && (entry.reason == guard::BlockReason::threatHost || entry.reason == guard::BlockReason::threatUrl);
        })) {
            const auto prompt = wide(exception) + L"은(는) 위험 사이트 목록에 있었습니다. 이 호스트의 차단과 HTTPS 검사를 예외로 둘까요?";
            if (MessageBoxW(w.optionsWindow, prompt.c_str(), L"위험 사이트 예외", MB_YESNO | MB_DEFBUTTON2 | MB_ICONWARNING) != IDYES) return;
        }
        work(w, [exception = std::move(exception), adding]() -> std::wstring {
            if (!guard::set_quick_exception(exception, adding)) return L"예외를 저장하지 못했습니다. 도메인 이름과 목록 한도를 확인하세요.";
            guard::notify_filter_cache();
            return wide(exception) + (adding ? L" 예외를 저장했습니다." : L" 예외를 해제했습니다.");
        });
        return;
    }
    if (id >= themeSystem && id <= themeDark) {
        const auto themeValue = static_cast<guard::ThemePreference>(id - themeSystem);
        if (themeValue == w.data.preferences.theme) return;
        work(w, [themeValue] {
            auto prefs = guard::read_preferences();
            prefs.theme = themeValue;
            return guard::save_preferences(prefs) ? L"테마를 저장했습니다." : L"테마를 저장하지 못했습니다.";
        });
        // The completion snapshot reconciles the preview if saving fails.
        if (w.pending) {
            w.data.preferences.theme = themeValue;
            tune_main(w);
            for (std::size_t i = 0; i < w.themes.size(); ++i)
                check_control(w.themes[i], i == static_cast<std::size_t>(themeValue));
            for (const auto window : {w.optionsWindow, w.main})
                if (IsWindowVisible(window) && !IsIconic(window))
                    RedrawWindow(window, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
        }
        return;
    }
    if (id == updateLists) {
        work(w, [] {
            if (!guard::update_filter_cache()) return L"필터를 내려받지 못했습니다. 이전 규칙을 계속 사용합니다.";
            guard::notify_filter_cache();
            return L"필터 목록을 갱신했습니다.";
        });
        return;
    }
    const auto selection = selected_entry(w);
    if (id == testEntry) {
        if (w.dnsTesting) return;
        const auto url = selection.empty() ? w.data.network.activeResolver : selection;
        w.dnsTesting = true;
        enable_control(w.test, false);
        label(w.optionState, L"DNS 연결을 확인하는 중…");
        try {
            std::thread([handle = w.main, url] {
                auto result = std::make_unique<std::wstring>(L"DNS 조회에 실패했습니다.");
                try {
                    const auto checked = guard::CloudflareDns(url).resolve("example.com", guard::DnsRecordType::ipv4);
                    if (checked.status == guard::DnsStatus::resolved) {
                        *result = L"DNS 조회 성공 · example.com → " + wide(checked.addresses.front());
                    }
                } catch (const std::exception&) {}
                if (PostMessageW(handle, dnsTestCompleted, 0, reinterpret_cast<LPARAM>(result.get()))) result.release();
            }).detach();
        } catch (const std::system_error&) {
            w.dnsTesting = false;
            enable_control(w.test, true);
            label(w.optionState, L"DNS 조회를 시작하지 못했습니다.");
        }
        return;
    }
    try {
        if (id >= addEntry && id <= resetEntries) {
            const auto list = w.page == Page::dns ? guard::NetworkList::dns :
                w.page == Page::threats ? guard::NetworkList::threats : guard::NetworkList::filters;
            const auto url = id == addEntry ? text(w.address) : selection;
            const auto change = id == addEntry ? guard::NetworkChange::add : id == removeEntry ?
                guard::NetworkChange::remove : id == selectEntry ? guard::NetworkChange::select : guard::NetworkChange::reset;
            work(w, [list, change, url] { return modify_list(list, change, url); });
            return;
        }
        if (id == saveProtection || id == createCertificate) {
            const auto mode = w.modeValue;
            guard::ProtectionSettings p{text(w.formEdit[0]), mode == 1 ? "*" : mode == 2 ? text(w.formEdit[1]) : "",
                mode == 2 ? text(w.formEdit[2]) : "",
                w.data.preferences.protection.certificate};
            if ((mode == 2 && p.inspectHost.empty()) || !valid_protection(p)) {
                label(w.optionState, L"예외 호스트, 검사 호스트와 경로를 확인하세요.");
                return;
            }
            work(w, [p = std::move(p), issue = id == createCertificate]() mutable -> std::wstring {
                auto prefs = guard::read_preferences();
                if (issue) {
                    if (guard::protection_status() != guard::ProtectionStatus::inactive) return L"보호를 먼저 끄세요.";
                    if (p.inspectHost == "*") {
                        const auto certificate = guard::prepare_inspection_authority(p.certificate);
                        if (!certificate) return L"인증서를 준비하지 못했습니다.";
                        p.certificate = certificate->thumbprint;
                    } else {
                        const auto certificate = guard::issue_inspection_identity(p.inspectHost);
                        if (!certificate) return L"검사 호스트에 사용할 인증서를 만들지 못했습니다.";
                        p.certificate = certificate->thumbprint;
                    }
                } else if (p.inspectHost != prefs.protection.inspectHost) {
                    p.certificate.clear();
                }
                prefs.protection = std::move(p);
                if (!guard::save_preferences(prefs)) return L"보호 설정을 저장하지 못했습니다.";
                return issue ? L"인증서가 준비됐습니다. 필요한 경우 신뢰를 누르세요." : L"다음 보호 시작부터 적용합니다.";
            });
            return;
        }
    } catch (const std::invalid_argument&) {
        label(w.optionState, L"호스트와 주소는 ASCII로 입력하세요.");
        return;
    }
    if (id == trustCertificate) {
        const bool trusted = guard::trust_inspection_identity(w.optionsWindow, w.data.preferences.protection.certificate);
        work(w, [trusted] { return trusted ? L"인증서를 신뢰했습니다." : L"인증서 신뢰를 완료하지 않았습니다."; });
    } else if (id == removeCertificate) {
        if (MessageBoxW(w.optionsWindow, L"현재 검사 인증서를 Windows에서 제거할까요?", L"검사 인증서 제거",
                        MB_ICONQUESTION | MB_YESNO | MB_DEFBUTTON2) != IDYES) return;
        work(w, [] {
            if (guard::protection_status() != guard::ProtectionStatus::inactive) return L"보호를 먼저 끄세요.";
            auto prefs = guard::read_preferences();
            if (!guard::remove_inspection_identity(prefs.protection.certificate)) return L"인증서를 제거하지 못했습니다.";
            prefs.protection.certificate.clear();
            return guard::save_preferences(prefs) ? L"검사 인증서를 제거했습니다." : L"설정을 저장하지 못했습니다.";
        });
    }
}

LRESULT control_colors(Window& w, HWND hwnd, HDC dc, HWND child) {
    const auto& c = hwnd == w.main ? w.mainUi : w.optionsUi;
    const auto& palette = c.colors();
    const auto background = (child == w.state || child == w.description || child == w.entries ||
                             child == w.certTitle || child == w.certDetail) ?
        palette.surface : palette.canvas;
    SetTextColor(dc, (child == w.description || child == w.feedback || child == w.pageHelp ||
                      child == w.optionState || child == w.certDetail) ? palette.muted : palette.text);
    SetBkColor(dc, background);
    SetDCBrushColor(dc, background);
    return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
}

void draw_entry(const Window& w, const DRAWITEMSTRUCT& item) {
    if (item.itemID >= w.shownEntries.size()) return;
    const auto& c = w.optionsUi;
    const auto& colors = c.colors();
    const auto flags = item.itemState;
    const bool selected = (flags & ODS_SELECTED) != 0;
    const bool contrast = selected && c.high_contrast();
    const auto background = selected ? (contrast ? colors.accent : colors.pressed) : colors.surface;
    const auto primary = contrast ? colors.onAccent : colors.text;
    const auto secondary = contrast ? colors.onAccent : colors.muted;
    auto box = item.rcItem;
    const auto& url = w.shownEntries[item.itemID];
    const std::string_view host(url.data(), std::min(url.find('\t'), url.size()));
    const auto record = w.page == Page::history && !w.viewingExceptions && item.itemID < w.data.recent.size() ?
        &w.data.recent[item.itemID] : nullptr;
    const bool active = w.page == Page::dns && url == w.data.network.activeResolver;
    const bool excepted = w.page == Page::history && (w.viewingExceptions || has_site_exception(w, host));
    ui::fill(item.hDC, box, background);
    if (selected) ui::fill(item.hDC, {box.left, box.top, box.left + c.px(3), box.bottom}, colors.accent);
    ui::fill(item.hDC, {box.left, box.bottom - c.px(1), box.right, box.bottom}, colors.line);
    box.right = ui::scroll_content_right(c,item.hwndItem,box.right);
    if (w.page == Page::requestLog && item.itemID < w.requestLog.size()) {
        const auto& entry = w.requestLog[item.itemID];
        const auto style = event_style(entry.reason, entry.source);
        ui::paint_indicator(item.hDC, c, {box.left + c.px(17), box.top + c.px(15)}, style.tone, primary);
        c.text(item.hDC, {box.left + c.px(27), box.top + c.px(4), box.right - c.px(13), box.top + c.px(25)},
               (std::wstring(style.name) + L"  ·  " + wide(entry.host + entry.target)).c_str(), ui::Type::strong, primary);
        const auto rule = request_rule(entry);
        const auto timing = entry.rule=="Filtered HTML cache" ? std::wstring(L"캐시") :
            std::to_wstring(entry.elapsedMs)+L" ms · 상위 연결 "+std::to_wstring(entry.upstreamMs)+L" ms";
        const auto summary = (entry.app.empty()?L"":entry.app+L" · ")+timing+L" · "+
            std::to_wstring(entry.bytes)+L" B · "+(entry.source.empty()?rule:wide(entry.source));
        c.text(item.hDC, {box.left + c.px(13), box.top + c.px(25), box.right - c.px(13), box.bottom - c.px(5)},
               summary.c_str(), ui::Type::caption, secondary);
        if ((flags & ODS_FOCUS) != 0) ui::frame(item.hDC, box, colors.focus, c.px(1));
        return;
    }
    const auto appWidth = std::min<LONG>(c.px(155), (box.right - box.left) / 3);
    const int titleRight = record ? box.right - appWidth - c.px(9) : box.right - c.px(active || excepted ? 75 : 13);
    c.text(item.hDC, {box.left + c.px(13), box.top + c.px(4), titleRight,
                     box.top + c.px(25)}, display_name(host).c_str(), ui::Type::strong, primary);
    if (record) {
        const std::wstring app(history_app_label(*record));
        c.text(item.hDC, {box.right - appWidth, box.top + c.px(4), box.right - c.px(13), box.top + c.px(25)},
               app.c_str(), ui::Type::strong, record->executable.empty() ? secondary : primary,
               DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    }
    std::wstring detail = wide(url);
    if (w.page==Page::apps && item.itemID<w.data.network.apps.size()) {
        const auto& itemRule=w.data.network.apps[item.itemID];
        detail=std::wstring(policyNames[static_cast<unsigned>(itemRule.mode)])+L" · "+itemRule.executable;
    }
    if (w.page == Page::appInspection && item.itemID < w.data.network.appInspectionExceptions.size()) {
        detail = w.data.network.appInspectionExceptions[item.itemID].executable;
    }
    if (w.page == Page::allowlist && item.itemID < guard::default_allowed_sites().size()) {
        detail = guard::default_allowed_sites()[item.itemID].service;
        detail += inspects_domain(w, url) ? L" · HTTPS 검사 설정됨" : L" · 하위 도메인 포함";
    }
    if (w.page == Page::history) {
        if (w.viewingExceptions) {
            detail = url.starts_with(guard::domainExceptionPrefix) ? L"이 도메인과 모든 하위 도메인에 적용됩니다." :
                L"이 호스트의 차단과 HTTPS 검사를 건너뜁니다.";
        } else if (record) {
            const auto style = event_style(record->reason, record->source);
            ui::paint_indicator(item.hDC, c, {box.left + c.px(17), box.top + c.px(34)}, style.tone, primary);
            detail = style.name;

            if (guard::event_kind(record->reason, record->source) == guard::EventKind::aiBlock) {
                detail += L"  ·  사용자 지정 이미지";
            } else {
                constexpr std::array reasons{L"", L"기본 도메인", L"구독 도메인", L"구독 경로",
                                             L"사용자 경로", L"위험 도메인", L"위험 주소", L"HTTPS 검사", L""};
                const auto reason = reasons[static_cast<unsigned>(record->reason)];
                if (*reason) detail += std::wstring(L"  ·  ") + reason;
                if (const auto note = compatibility_note(record->source); note && record->reason == guard::BlockReason::siteDenied)
                    detail += std::wstring(L"  ·  Cloudflare 403  ·  ") + note;
                else if (!record->source.empty() && record->source != "FW3 Guard") detail += L"  ·  " + wide(record->source);
            }
            detail += L"  ·  " + count_label(record->hits) + L"회";
            FILETIME utc{static_cast<DWORD>(record->time), static_cast<DWORD>(record->time >> 32)}, local{};
            SYSTEMTIME clock{};
            if (FileTimeToLocalFileTime(&utc, &local) && FileTimeToSystemTime(&local, &clock)) {
                wchar_t time[20]{};
                swprintf_s(time, L"%02u:%02u:%02u", clock.wHour, clock.wMinute, clock.wSecond);
                detail += L"  ·  ";
                detail += time;
            }
        }
    }
    const bool lowerBadge = record && excepted;
    c.text(item.hDC, {box.left + c.px(record ? 27 : 13), box.top + c.px(25), box.right - c.px(lowerBadge ? 75 : 13), box.bottom - c.px(5)},
           detail.c_str(), ui::Type::caption, secondary);
    if (active || excepted) c.text(item.hDC, {box.right - c.px(70), box.top + c.px(lowerBadge ? 25 : 4), box.right - c.px(11),
                               lowerBadge ? box.bottom - c.px(5) : box.top + c.px(25)}, excepted ? L"예외 적용" : L"사용 중", ui::Type::strong, contrast ? primary : colors.positive,
                      DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
    if ((flags & ODS_FOCUS) != 0) ui::frame(item.hDC, box, colors.focus, c.px(1));
}

void draw_port(const Window& w, const DRAWITEMSTRUCT& item) {
    if (item.itemID >= w.ports.data.entries.size()) return;
    const auto& row = w.ports.data.entries[item.itemID];
    const auto& c = w.optionsUi;
    const auto& colors = c.colors();
    auto box = item.rcItem;
    const bool selected = (item.itemState & ODS_SELECTED) != 0;
    const bool contrast = selected && c.high_contrast();
    const auto primary = contrast ? colors.onAccent : colors.text;
    const auto secondary = contrast ? colors.onAccent : colors.muted;
    ui::fill(item.hDC, box, selected ? (contrast ? colors.accent : colors.pressed) : colors.surface);
    if (selected) ui::fill(item.hDC, {box.left, box.top, box.left + c.px(3), box.bottom}, colors.accent);
    ui::fill(item.hDC, {box.left, box.bottom - c.px(1), box.right, box.bottom}, colors.line);
    box.right = ui::scroll_content_right(c,item.hwndItem,box.right);
    auto title = port_name(row);
    if (row.blocked) title += w.ports.data.policyApplies ? L"  ·  차단 규칙 켜짐" : L"  ·  차단 규칙 저장됨";
    constexpr UINT alignRight = DT_RIGHT | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX;
    c.text(item.hDC, {box.left + c.px(13), box.top + c.px(4), box.right - c.px(114), box.top + c.px(25)},
           title.c_str(), ui::Type::strong, primary);
    const auto number = port_number(row);
    c.text(item.hDC, {box.right - c.px(106), box.top + c.px(4), box.right - c.px(13), box.top + c.px(25)},
           number.c_str(), ui::Type::strong, primary, alignRight);
    auto detail = row.processName;
    if (!detail.empty()) detail += L"  ·  ";
    detail += row.addresses.empty() ? L"현재 수신 포트 없음" : row.external ? L"네트워크" : L"이 PC에서만";
    for (std::size_t i = 0; i < row.addresses.size(); ++i) detail += (i ? L", " : L"  ·  ") + row.addresses[i];
    c.text(item.hDC, {box.left + c.px(13), box.top + c.px(25), box.right - c.px(13), box.bottom - c.px(5)},
           detail.c_str(), ui::Type::caption, secondary);
    if ((item.itemState & ODS_FOCUS) != 0) ui::frame(item.hDC, box, colors.focus, c.px(1));
}

void history_context_menu(Window& w, HWND list, POINT where) {
    const bool keyboard = where.x == -1 && where.y == -1;
    POINT client = where;
    LRESULT index = SendMessageW(list, LB_GETCURSEL, 0, 0);
    if (!keyboard) {
        if (!ScreenToClient(list, &client)) return;
        const auto hit = SendMessageW(list, LB_ITEMFROMPOINT, 0, MAKELPARAM(client.x, client.y));
        if (HIWORD(hit)) return;
        index = LOWORD(hit);
    }
    if (index < 0 || static_cast<std::size_t>(index) >= w.data.recent.size()) return;
    RECT row{};
    if (SendMessageW(list, LB_GETITEMRECT, index, reinterpret_cast<LPARAM>(&row)) == LB_ERR ||
        (!keyboard && !PtInRect(&row, client))) return;
    const auto host = w.data.recent[static_cast<std::size_t>(index)].host;
    if (!guard::valid_hostname(host)) return;

    if (keyboard) {
        where = {row.left, row.bottom};
        ClientToScreen(list, &where);
    } else {
        SetFocus(list);
        SendMessageW(list, LB_SETCURSEL, index, 0);
        update_history_buttons(w);
    }
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, searchHistorySite, L"구글에서 해당 사이트 검색");
    const auto command = ui::track_popup_menu(w.optionsUi, menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_LEFTALIGN,
        where.x, where.y, w.optionsWindow, {{searchHistorySite, ui::ToolIcon::search}});
    DestroyMenu(menu);
    if (command != searchHistorySite) return;

    const auto url = L"https://www.google.com/search?q=" + wide(host);
    SHELLEXECUTEINFOW request{sizeof(request)};
    request.fMask = SEE_MASK_FLAG_NO_UI;
    request.hwnd = w.optionsWindow;
    request.lpVerb = L"open";
    request.lpFile = url.c_str();
    request.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&request)) label(w.optionState, L"기본 브라우저에서 검색을 열 수 없습니다.");
}

LRESULT CALLBACK entries_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    if (message == WM_CONTEXTMENU) {
        auto& w = *reinterpret_cast<Window*>(data);
        if (hwnd == w.entries && w.page == Page::history && !w.viewingExceptions) {
            history_context_menu(w, hwnd, {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
            return 0;
        }
    }
    if (message == WM_KEYDOWN && wp == 'C' && (GetKeyState(VK_CONTROL) & 0x8000) && GetDlgCtrlID(hwnd) == 310) {
        const auto& w = *reinterpret_cast<const Window*>(data);
        if (w.page == Page::history || w.page == Page::allowlist || w.page == Page::requestExceptions) {
            const auto entry = selected_entry(w);
            if (!entry.empty()) (void)ui::copy_text(w.optionsWindow, wide(entry));
            return 0;
        }
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(hwnd, entries_proc, id);
    const auto result = DefSubclassProc(hwnd, message, wp, lp);
    if (message == WM_PAINT && SendMessageW(hwnd, LB_GETCOUNT, 0, 0) == 0) {
        const auto& w = *reinterpret_cast<const Window*>(data);
        const auto& c = w.optionsUi;
        RECT bounds{};
        GetClientRect(hwnd, &bounds);
        const auto dc = GetDC(hwnd);
        if (dc) {
            const LONG center = (bounds.top + bounds.bottom) / 2;
            constexpr UINT centered = DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX;
            const bool ports = GetDlgCtrlID(hwnd) == portList;
            const auto title = ports ? (w.pending || w.portsReading ? L"앱 포트를 조회하는 중" : L"표시할 앱 포트가 없습니다") :
                w.page == Page::requestLog ? L"표시할 요청이 없습니다" :
                w.page==Page::apps ? L"모든 앱이 기본 보호를 사용합니다" :
                w.page == Page::appInspection ? L"등록된 앱별 HTTPS 예외가 없습니다" :
                w.page == Page::requestExceptions ? L"등록된 URL 예외가 없습니다" :
                w.page == Page::history ? (w.viewingExceptions ? L"추가한 예외가 없습니다" :
                L"최근 차단이나 접속 오류가 없습니다") : L"구독 목록이 비어 있습니다";
            const auto hint =
                w.page == Page::requestLog ? L"보호를 켠 상태에서 웹페이지를 열면 요청이 표시됩니다." :
                w.page == Page::requestExceptions ? L"HTTP 또는 HTTPS 주소와 파일 경로를 입력하세요." :
                w.page==Page::apps ? L"찾아보기에서 실행 파일을 선택하세요." :
                w.page == Page::appInspection ? L"주소와 실행 파일을 입력해 추가하세요." :
                ports ? (w.pending || w.portsReading ? L"" : L"앱이 포트를 연 뒤 새로 고침하세요.") : w.page == Page::history ? (w.viewingExceptions ?
                L"차단 내역에서 호스트를 선택해 추가할 수 있습니다." :
                L"보호를 켠 뒤 새로 고침하면 최근 차단을 확인할 수 있습니다.") :
                L"추천 목록에서 선택하거나 주소를 입력해 추가하세요.";
            c.text(dc, {c.px(12), center - c.px(21), bounds.right - c.px(12), center},
                   title, ui::Type::strong, c.colors().text, centered);
            c.text(dc, {c.px(12), center + c.px(4), bounds.right - c.px(12), center + c.px(24)},
                   hint, ui::Type::caption, c.colors().muted, centered);
            ReleaseDC(hwnd, dc);
        }
    }
    return result;
}

LRESULT CALLBACK options_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE) {
        auto* w = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        w->optionsWindow = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(w));
    }
    auto* w = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!w) return DefWindowProcW(hwnd, message, wp, lp);
    switch (message) {
        case WM_CREATE: {
            for (int i = 0; i < static_cast<int>(sections.size()); ++i) {
                w->nav[i] = control(hwnd, L"BUTTON", sections[i].title, WS_TABSTOP | BS_CHECKBOX, sectionBase + i);
                const auto tip=std::wstring(sections[i].title)+L"  (Ctrl+"+std::to_wstring(i+1)+L") · F6으로 설정과 메뉴 사이 이동";
                ui::add_tooltip(w->nav[i],tip.c_str());
            }
            for (int i = 0; i < static_cast<int>(w->tabs.size()); ++i)
                w->tabs[i] = control(hwnd, L"BUTTON", L"", WS_TABSTOP | BS_CHECKBOX, tabBase + i);
            for (auto tab:w->tabs) ui::add_tooltip(tab,L"이전 탭 Ctrl+Shift+Tab · 다음 탭 Ctrl+Tab");
            w->pageTitle = control(hwnd, L"STATIC", L"", SS_CENTERIMAGE);
            w->pageHelp = control(hwnd, L"STATIC", L"", SS_LEFT);
            w->optionState = control(hwnd, L"STATIC", L"", SS_LEFT);
            w->modeLabel = control(hwnd, L"STATIC", L"HTTPS 검사 범위", SS_CENTERIMAGE);
            w->mode = button(hwnd, L"", inspectionMode);
            w->certTitle = control(hwnd, L"STATIC", L"", SS_CENTERIMAGE);
            w->certDetail = control(hwnd, L"STATIC", L"", SS_CENTERIMAGE);
            constexpr std::array fieldNames{L"차단 예외 호스트", L"HTTPS 검사 호스트", L"직접 차단할 URL 경로"};
            for (std::size_t i = 0; i < fieldNames.size(); ++i) {
                w->formLabel[i] = control(hwnd, L"STATIC", fieldNames[i], SS_CENTERIMAGE);
                w->formEdit[i] = control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 300 + static_cast<int>(i));
                SendMessageW(w->formEdit[i], EM_SETLIMITTEXT, 4096, 0);
            }
            constexpr std::array cues{L"예: example.com, example.org", L"예: example.com", L"선택 사항 · 예: /ads/"};
            for (std::size_t i = 0; i < cues.size(); ++i) SendMessageW(w->formEdit[i], EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(cues[i]));
            w->entries = control(hwnd, L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED |
                LBS_HASSTRINGS | WS_TABSTOP | WS_VSCROLL | WS_BORDER, 310);
            SetWindowSubclass(w->entries, entries_proc, 1, reinterpret_cast<DWORD_PTR>(w));
            w->address = control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 311);
            SendMessageW(w->address, EM_SETLIMITTEXT, 1024, 0);
            SendMessageW(w->address, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"https://"));
            w->add = button(hwnd, L"추가", addEntry);
            w->remove = button(hwnd, L"제거", removeEntry);
            w->use = button(hwnd, L"사용", selectEntry);
            w->allowHost = button(hwnd, L"예외 추가", exceptionMenu);
            w->allowDomain = button(hwnd, L"도메인 예외…", addDomainException);
            w->exceptionDomain = control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, domainExceptionInput);
            SendMessageW(w->exceptionDomain, EM_SETLIMITTEXT, 256, 0);
            SendMessageW(w->exceptionDomain, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"예: oaiusercontent.com"));
            w->revokeHost = button(hwnd, L"예외 해제", removeException);
            w->historyRefresh = button(hwnd, L"새로 고침", refreshHistory);
            w->cancelException = button(hwnd, L"편집 취소", cancelExceptionEdit);
            w->compatibility = control(hwnd, L"BUTTON", L"자동 호환", WS_TABSTOP | BS_CHECKBOX, toggleCompatibility);
            ui::add_tooltip(w->compatibility, L"앱이 30초 안에 검사 인증서를 두 번 거부하면 2분간, Cloudflare 인증·반복 거부 시 10분간 해당 앱과 호스트의 새 연결에서 HTTPS 검사와 경로 차단을 쉽니다. 도메인 차단과 DPI는 유지합니다.");
            w->portEntries = control(hwnd, L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED |
                LBS_HASSTRINGS | WS_TABSTOP | WS_VSCROLL | WS_BORDER, portList);
            SetWindowSubclass(w->portEntries, entries_proc, 1, reinterpret_cast<DWORD_PTR>(w));
            w->portSwitch = control(hwnd, L"BUTTON", L"외부 수신 차단", WS_TABSTOP | BS_CHECKBOX, togglePort);
            ui::add_tooltip(w->portSwitch, L"선택한 실행 파일, 프로토콜과 포트에만 Windows 수신 차단 규칙을 적용합니다.");
            w->portRefresh = button(hwnd, L"새로 고침", refreshPorts);
            w->portPath = control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | ES_READONLY | WS_TABSTOP, 319);
            SendMessageW(w->portPath, EM_SETCUEBANNER, FALSE, reinterpret_cast<LPARAM>(L"선택한 실행 파일 경로"));
            w->test = button(hwnd, L"연결 확인", testEntry);
            w->reset = button(hwnd, L"기본값", resetEntries);
            ui::add_tooltip(w->reset, L"기본 목록으로 복원");
            w->update = button(hwnd, L"지금 업데이트", updateLists);
            w->catalog = button(hwnd, L"추천 목록…", filterCatalog);
            w->detectors = control(hwnd, L"BUTTON", L"광고 차단 감지 스크립트 대응", WS_TABSTOP | BS_CHECKBOX, detectorGuard);
            w->kakaoBannerButton = control(hwnd, L"BUTTON", L"카카오톡 배너·팝업 숨기기", WS_TABSTOP | BS_CHECKBOX, toggleKakaoBanner);
            w->defaultAllowlist = control(hwnd, L"BUTTON", L"기본 허용 목록 사용", WS_TABSTOP | BS_CHECKBOX, toggleAllowlist);
            w->inspectDomain = button(hwnd, L"선택한 도메인 검사", toggleDomainInspection);
            w->inspectionHost = control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 322);
            w->inspectionApp = control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 323);
            SendMessageW(w->inspectionHost, EM_SETLIMITTEXT, 256, 0);
            SendMessageW(w->inspectionApp, EM_SETLIMITTEXT, 512, 0);
            SendMessageW(w->inspectionHost, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"호스트 또는 *.도메인"));
            SendMessageW(w->inspectionApp, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"실행 파일(.exe) 전체 경로"));
            w->appMode=button(hwnd,policyNames[0],choosePolicy);
            w->applyMode=button(hwnd,L"정책 적용",savePolicy);
            ui::add_tooltip(w->applyMode,L"방화벽 차단을 켜거나 끌 때 관리자 승인이 필요합니다.");
            w->browseApp = button(hwnd, L"찾아보기…", browseInspectionApp);
            w->addAppException = button(hwnd, L"예외 추가", addAppInspectionException);
            w->removeAppException = button(hwnd, L"예외 제거", removeAppInspectionException);
            w->requestAddress = control(hwnd, L"EDIT", L"", ES_AUTOHSCROLL | WS_TABSTOP, 324);
            SendMessageW(w->requestAddress, EM_SETLIMITTEXT, 1024, 0);
            SendMessageW(w->requestAddress, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"https://example.com/login/widget.js"));
            w->addRequestRule = button(hwnd, L"예외 추가", addRequestException);
            w->removeRequestRule = button(hwnd, L"예외 제거", removeRequestException);
            w->logDetails = control(hwnd, L"EDIT", L"", ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 325);
            w->acceleration=control(hwnd,L"BUTTON",L"웹 가속",WS_TABSTOP|BS_CHECKBOX,toggleAcceleration);
            w->clearCache=button(hwnd,L"캐시 비우기",clearFilteredCache);
            ui::add_tooltip(w->acceleration,L"정제한 공개 HTML을 최대 2분간 재사용하고 DNS를 미리 조회합니다. TLS 사전 준비 시 일부 공개 CDN에 인증 정보 없이 HEAD 요청을 보냅니다.");
            ui::add_tooltip(w->clearCache,L"Guard의 필터 캐시를 비웁니다. 누적 통계는 유지됩니다.");
            w->logAdd = button(hwnd, L"URL 예외 추가", addLogException);
            w->extensionFolder=button(hwnd,L"웹 확장 폴더",webExtension);
            ui::add_tooltip(w->extensionFolder,L"Chrome과 Edge에서 광고를 직접 표시하고 학습할 수 있는 확장 폴더를 엽니다.");
            w->aiToggle=control(hwnd,L"BUTTON",L"AI로 광고 분석",WS_TABSTOP|BS_CHECKBOX,toggleAI);
            w->aiTrain=button(hwnd,L"지금 학습",trainAI);
            ui::add_tooltip(w->aiTrain,L"웹 확장의 판정으로 학습하고 검증을 통과한 모델만 적용합니다.");
            w->aiRefresh=button(hwnd,L"새로 고침",refreshAI);
            w->youtubeAds = control(hwnd, L"BUTTON", L"동영상 광고 및 쇼핑 카드 차단", WS_TABSTOP | BS_CHECKBOX, toggleYouTubeAds);
            w->hideShorts = control(hwnd, L"BUTTON", L"Shorts 숨기기", WS_TABSTOP | BS_CHECKBOX, toggleHideShorts);
            w->youtubeNote = control(hwnd, L"STATIC", L"홈, 검색 결과, 추천 영상과 메뉴에서 Shorts를 숨깁니다. 직접 연 Shorts 링크는 계속 재생할 수 있습니다.", SS_LEFT);
            w->automaticProtection = control(hwnd, L"BUTTON", L"앱을 시작할 때 광고 차단 켜기",
                                             WS_TABSTOP | BS_CHECKBOX, toggleAutomaticProtection);
            w->activity=control(hwnd,L"BUTTON",L"앱별 통신 분석",WS_TABSTOP|BS_CHECKBOX,toggleActivity);
            w->notices=control(hwnd,L"BUTTON",L"앱의 첫 외부 요청 알림",WS_TABSTOP|BS_CHECKBOX,toggleNotices);
            w->telemetry=control(hwnd,L"BUTTON",L"알려진 사용 통계 수집 서버 차단",WS_TABSTOP|BS_CHECKBOX,toggleTelemetry);
            w->windowsStartup = control(hwnd, L"BUTTON", L"Windows 로그인 시 트레이에서 실행",
                                         WS_TABSTOP | BS_CHECKBOX, toggleWindowsStartup);
            ui::add_tooltip(w->detectors, L"검사 중인 사이트에서 알려진 감지 전용 스크립트에 대응합니다.");
            ui::add_tooltip(w->kakaoBannerButton, L"FW3 Guard가 실행되는 동안 카카오톡의 하단 배너와 광고 팝업을 숨깁니다.");
            w->save = button(hwnd, L"보호 설정 저장", saveProtection);
            w->issue = button(hwnd, L"인증서 준비", createCertificate);
            w->trust = button(hwnd, L"인증서 신뢰…", trustCertificate);
            w->revoke = button(hwnd, L"인증서 제거", removeCertificate);
            w->themeLabel = control(hwnd, L"STATIC", L"화면 테마", SS_LEFT);
            constexpr std::array themes{L"Windows 설정", L"밝게", L"어둡게"};
            for (int i = 0; i < 3; ++i)
                w->themes[i] = control(hwnd, L"BUTTON", themes[i], WS_TABSTOP | BS_CHECKBOX, themeSystem + i);
            show_form(*w);
            tune_options(*w);
            redraw_options(*w, true);
            return 0;
        }
        case WM_COMMAND:
            if (LOWORD(wp) == IDCANCEL) {
                if (w->page == Page::history && w->viewingExceptions && !w->editingException.empty() && !w->pending) {
                    option_command(*w, cancelExceptionEdit);
                } else SendMessageW(hwnd, WM_CLOSE, 0, 0);
                return 0;
            }
            if (HIWORD(wp) == BN_CLICKED) option_command(*w, LOWORD(wp));
            else if (LOWORD(wp) == domainExceptionInput && HIWORD(wp) == EN_CHANGE && w->page == Page::history) {
                update_history_buttons(*w);
            }
            else if (LOWORD(wp) == 310 && HIWORD(wp) == LBN_DBLCLK && w->page == Page::history &&
                     w->viewingExceptions && !w->pending) {
                const auto selected = selected_entry(*w);
                if (!selected.empty()) {
                    w->editingException = selected;
                    label(w->exceptionDomain, wide(selected));
                    update_history_buttons(*w);
                    SetFocus(w->exceptionDomain);
                    SendMessageW(w->exceptionDomain, EM_SETSEL, 0, -1);
                }
            }
            else if (HIWORD(wp) == LBN_SELCHANGE) {
                if (w->page==Page::apps) {
                    const auto i=static_cast<std::size_t>(SendMessageW(w->entries,LB_GETCURSEL,0,0));
                    if (i<w->data.network.apps.size()) {
                        const auto& rule=w->data.network.apps[i];
                        w->chosenMode=static_cast<unsigned>(rule.mode);
                        label(w->appMode,policyNames[w->chosenMode]);
                        label(w->inspectionApp,rule.executable);
                        label(w->optionState,policyInfo[w->chosenMode]);
                    }
                    return 0;
                }
                if (w->page == Page::requestLog) {
                    update_request_log_details(*w);
                    return 0;
                }
                if (w->page == Page::allowlist) {
                    update_allowlist_button(*w);
                    return 0;
                }
                if (w->page == Page::history) {
                    if (!w->editingException.empty() && selected_entry(*w) != w->editingException) clear_exception_edit(*w);
                    update_history_buttons(*w);
                    if (!w->pending && !w->viewingExceptions) label(w->optionState, history_status(*w));
                }
                else redraw_options(*w, false);
            }
            return 0;
        case WM_SHOWWINDOW:
            watch_request_log(*w, wp != FALSE);
            break;
        case WM_TIMER:
            if (wp == requestLogTimer && w->page == Page::requestLog && !IsIconic(hwnd)) {
                poll_request_log(*w);
                return 0;
            }
            break;
        case WM_SIZE: layout_options(*w); return 0;
        case WM_GETMINMAXINFO: {
            const auto size = ui::window_size(hwnd, GetDpiForWindow(hwnd), 650, 516);
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {size.cx, size.cy};
            return 0;
        }
        case WM_DPICHANGED: ui::apply_dpi_rect(hwnd, *reinterpret_cast<const RECT*>(lp)); tune_options(*w); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(hwnd, &paint);
            RECT bounds{};
            GetClientRect(hwnd, &bounds);
            const auto& c = w->optionsUi;
            ui::fill(dc, bounds, c.colors().canvas);
            ui::fill(dc, {0, 0, c.px(165), bounds.bottom}, c.colors().subtle);
            ui::fill(dc, {0, 0, c.px(9), bounds.bottom}, c.colors().surface);
            ui::fill(dc, {c.px(165), 0, c.px(166), bounds.bottom}, c.colors().line);
            ui::draw_tool_icon(dc, c, active_section(*w).icon, {c.px(192), c.px(20)}, c.colors().accent);
            if (w->page == Page::ai) paint_learning(dc,*w,c.dip(bounds.right)-24);
            if (IsWindowVisible(w->certTitle)) {
                RECT child{};
                GetWindowRect(w->certTitle, &child);
                MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT*>(&child), 2);
                const RECT card{child.left - c.px(13), child.top - c.px(7), child.right + c.px(13),
                                child.top + c.px(48)};
                ui::fill(dc, card, c.colors().surface);
                ui::fill(dc, {card.left, card.top, card.left + c.px(3), card.bottom},
                         w->data.certificateTrusted ? c.colors().positive : c.colors().border);
            }
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORLISTBOX: return control_colors(*w, hwnd, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        case WM_CTLCOLOREDIT: return reinterpret_cast<LRESULT>(ui::edit_colors(w->optionsUi, reinterpret_cast<HDC>(wp)));
        case WM_MEASUREITEM:
            if (wp == 310 || wp == portList) {
                reinterpret_cast<MEASUREITEMSTRUCT*>(lp)->itemHeight = ui::scale(49, GetDpiForWindow(hwnd));
                return TRUE;
            }
            break;
        case WM_DRAWITEM:
            if (wp == portList) {
                draw_port(*w, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
                return TRUE;
            }
            if (wp == 310) {
                draw_entry(*w, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp));
                return TRUE;
            }
            if (ui::draw_button(w->optionsUi, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp))) return TRUE;
            break;
        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;
        case WM_NCDESTROY:
            w->requestWatching = false;
            w->optionsWindow = nullptr;
            w->drawnPage.reset();
            w->shownEntries.clear();
            w->shownResolver.clear();
            w->editingException.clear();
            break;
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}

void open_options(Window& w, Page page) {
    clear_exception_edit(w);
    if (w.viewingExceptions) w.drawnPage.reset();
    w.viewingExceptions = false;
    w.page = page;
    if (w.optionsWindow) {
        redraw_options(w, true);
        if (IsIconic(w.optionsWindow)) ShowWindow(w.optionsWindow, SW_RESTORE);
        else if (!IsWindowVisible(w.optionsWindow)) {
            ui::show_window(w.optionsWindow, optionsPlacement, SW_SHOW);
        }
        SetForegroundWindow(w.optionsWindow);
        return;
    }
    RECT owner{};
    GetWindowRect(w.main, &owner);
    const auto dpi = GetDpiForWindow(w.main);
    const auto hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, optionsClass, L"FW3 Guard 옵션",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, owner.left + ui::scale(42, dpi), owner.top + ui::scale(42, dpi),
        ui::scale(720, dpi), ui::scale(540, dpi), w.main, nullptr, GetModuleHandleW(nullptr), &w);
    if (hwnd) ui::show_window(hwnd, optionsPlacement, SW_SHOW);
}

void toggle_protection(Window& w) {
    work(w, [] {
        const auto state = guard::protection_status();
        if (state == guard::ProtectionStatus::inactive) return protection_result(guard::start_protection(guard::read_preferences().protection));
        if (state == guard::ProtectionStatus::active || state == guard::ProtectionStatus::recoveryRequired) {
            return protection_result(guard::stop_protection());
        }
        return L"보호 상태를 확인할 수 없습니다.";
    });
}

void stop_and_exit(Window& w) {
    if (w.pending) return;
    w.exitAfterStop = true;
    work(w, [] { return protection_result(guard::stop_protection()); });
}

void tray_menu(Window& w, POINT where) {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    const auto state = guard::protection_status();
    const auto action = state == guard::ProtectionStatus::active ? L"보호 끄기" :
        state == guard::ProtectionStatus::recoveryRequired ? L"Windows 프록시 복구" : L"보호 켜기";
    const auto enable = w.pending ? MF_GRAYED : MF_ENABLED;
    AppendMenuW(menu, MF_STRING, trayOpen, L"FW3 Guard 열기");
    SetMenuDefaultItem(menu, trayOpen, FALSE);
    AppendMenuW(menu, MF_STRING | enable, trayOptions, L"옵션");
    AppendMenuW(menu, MF_STRING | enable, trayHistory, L"최근 차단 내역");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (state == guard::ProtectionStatus::unavailable ? MF_GRAYED : enable), trayToggle, action);
    AppendMenuW(menu, MF_STRING | enable, trayExit, L"보호 끄고 종료");
    SetForegroundWindow(w.main);
    const auto command = ui::track_popup_menu(w.mainUi, menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_RIGHTALIGN |
        TPM_BOTTOMALIGN, where.x, where.y, w.main,
        {{trayOpen, ui::ToolIcon::explorer}, {trayOptions, ui::ToolIcon::settings},
         {trayHistory, ui::ToolIcon::history}, {trayToggle, ui::ToolIcon::shield}, {trayExit, ui::ToolIcon::stop}});
    DestroyMenu(menu);
    PostMessageW(w.main, WM_NULL, 0, 0);
    auto icon = tray_icon(w);
    Shell_NotifyIconW(NIM_SETFOCUS, &icon);
    if (command) PostMessageW(w.main, WM_COMMAND, command, 0);
}

LRESULT CALLBACK main_proc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE) {
        auto* w = static_cast<Window*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        w->main = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(w));
    }
    auto* w = reinterpret_cast<Window*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!w) return DefWindowProcW(hwnd, message, wp, lp);
    if (w->shellRestartMessage && message == w->shellRestartMessage) {
        w->trayAdded = false;
        update_tray(*w);
        return 0;
    }
    switch (message) {
        case WM_CREATE:
            w->shellRestartMessage = RegisterWindowMessageW(L"TaskbarCreated");
            w->dpiButton = control(hwnd, L"BUTTON", L"DPI 차단 방지", WS_TABSTOP | BS_CHECKBOX, toggleDpi);
            ui::add_tooltip(w->dpiButton, L"예외 사이트도 새 HTTPS 연결에서 첫 TLS 메시지를 나눠 전송합니다. 예외의 차단과 검사는 계속 건너뜁니다.");
            w->switchButton = control(hwnd, L"BUTTON", L"광고 차단", WS_TABSTOP | BS_CHECKBOX, toggle);
            w->refreshButton = control(hwnd, L"BUTTON", L"새로 고침", WS_TABSTOP, refresh);
            w->optionsButton = control(hwnd, L"BUTTON", L"옵션", WS_TABSTOP, options);
            w->state = control(hwnd, L"STATIC", L"", SS_CENTERIMAGE);
            w->description = control(hwnd, L"STATIC", L"", SS_LEFT);
            w->feedback = control(hwnd, L"STATIC", L"", SS_LEFT);
            w->listsShortcut = button(hwnd, L"필터 목록", openLists);
            w->dnsShortcut = button(hwnd, L"DNS 서버", openDns);
            w->toolbar.attach(hwnd, w->mainUi, nullptr);
            tune_main(*w);
            ui::add_tooltip(w->refreshButton, L"보호 상태 새로 고침");
            ui::add_tooltip(w->optionsButton, L"옵션");
            return 0;
        case portsCompleted: {
            std::unique_ptr<PortUpdate> ready(reinterpret_cast<PortUpdate*>(lp));
            const bool changesRule = ready->changesRule;
            if (changesRule) w->pending = false;
            else w->portsReading = false;
            if (w->closing && !w->pending) { DestroyWindow(w->main); return 0; }
            show_ports(*w, std::move(*ready));
            if (changesRule) render(*w, false);
            else if (w->page == Page::ports) redraw_options(*w, false);
            return 0;
        }
        case historyCompleted: {
            const std::unique_ptr<HistoryUpdate> ready(reinterpret_cast<HistoryUpdate*>(lp));
            if (wp != w->historyRequest) return 0;
            w->historyReading = false;
            if (ready->recent) apply_history(*w, std::move(*ready->recent), &ready->exceptions);
            else if (w->optionsWindow && w->page == Page::history) label(w->optionState, L"차단 내역을 조회하지 못했습니다.");
            return 0;
        }
        case dnsTestCompleted: {
            const std::unique_ptr<std::wstring> ready(reinterpret_cast<std::wstring*>(lp));
            w->dnsTesting = false;
            if (!w->pending && w->optionsWindow && w->page == Page::dns) {
                enable_control(w->test, true);
                label(w->optionState, *ready);
            }
            return 0;
        }
        case learningCompleted: {
            const std::unique_ptr<guard::detection::Learning> result(reinterpret_cast<guard::detection::Learning*>(lp));
            w->readingLearning = w->training = false;
            w->learning = std::move(*result);
            if (w->optionsWindow && w->page == Page::ai) {
                redraw_options(*w,false);
                InvalidateRect(w->optionsWindow,nullptr,FALSE);
            }
            return 0;
        }
        case completed: {
            const std::unique_ptr<Snapshot> ready(reinterpret_cast<Snapshot*>(lp));
            const bool themeChanged = !w->loaded || ready->preferences.theme != w->data.preferences.theme;
            const bool formChanged = ready->preferences.protection.inspectHost != w->data.preferences.protection.inspectHost ||
                ready->preferences.protection.pathPrefix != w->data.preferences.protection.pathPrefix ||
                ready->preferences.protection.allowedHosts != w->data.preferences.protection.allowedHosts;
            w->data = std::move(*ready);
            if (!w->editingException.empty() && std::ranges::find(w->data.exceptions, w->editingException) == w->data.exceptions.end()) {
                clear_exception_edit(*w);
            }
            if (!w->loaded && !w->data.toolbarPath.empty()) {
                w->toolbarPath = w->data.toolbarPath;
                w->toolbar.attach_file(hwnd, w->mainUi, w->toolbarPath.c_str(), 0);
            }
            w->loaded = true;
            w->pending = false;
            if (w->closing) { DestroyWindow(w->main); return 0; }
            if (w->exitAfterStop) {
                w->exitAfterStop = false;
                if (w->data.protection == guard::ProtectionStatus::inactive) { DestroyWindow(w->main); return 0; }
                show_dashboard(*w);
            }
            if (themeChanged) tune_main(*w);
            if (formChanged && w->optionsWindow) show_form(*w);
            render(*w, true);
            return 0;
        }
        case WM_COMMAND:
            if (HIWORD(wp) != BN_CLICKED) return 0;
            if (LOWORD(wp) == trayOpen) { show_dashboard(*w); return 0; }
            if (w->pending) return 0;
            switch (LOWORD(wp)) {
                case toggleDpi:
                    work(*w, [on = !w->data.network.dpiProtection] {
                        if (!guard::set_dpi_protection(on)) return L"DPI 설정을 저장하지 못했습니다.";
                        guard::notify_filter_cache();
                        return on ? L"새 HTTPS 연결에 DPI 차단 방지를 적용합니다." : L"DPI 차단 방지를 껐습니다.";
                    });
                    break;
                case toggle:
                case trayToggle: toggle_protection(*w); break;
                case trayExit: stop_and_exit(*w); break;
                case refresh: work(*w, [] { return L""; }); break;
                case trayOptions: show_dashboard(*w); open_options(*w, Page::protection); break;
                case trayHistory:
                    show_dashboard(*w);
                    open_options(*w, Page::history);
                    refresh_history(*w);
                    break;
                case options: open_options(*w, Page::protection); break;
                case openLists: open_options(*w, Page::filters); break;
                case openDns: open_options(*w, Page::dns); break;
            }
            return 0;
        case guard::showDashboard: show_dashboard(*w); return 0;
        case guard::refreshKakaoBanner:
            w->kakaoBannerFailed = !w->kakaoBanner.enable(hwnd, guard::kakao_banner_enabled());
            if (w->optionsWindow && w->page == Page::filters) redraw_options(*w, false);
            return 0;
        case guard::newApplication:
            if (!SetTimer(w->main,6250,250,nullptr)) activity_notices(*w);
            return 0;
        case guard::closeDashboard:
            if (w->pending) w->closing = true;
            else DestroyWindow(w->main);
            return 0;
        case trayEvent:
            switch (LOWORD(lp)) {
                case NIN_SELECT: case NIN_KEYSELECT:
                    show_dashboard(*w);
                    return 0;
                case WM_CONTEXTMENU: {
                    POINT anchor{GET_X_LPARAM(wp), GET_Y_LPARAM(wp)};
                    if (!anchor.x && !anchor.y) GetCursorPos(&anchor);
                    tray_menu(*w, anchor);
                    return 0;
                }
            }
            return 0;
        case WM_TIMER:
            if (wp==6250) {
                KillTimer(w->main,6250);
                activity_notices(*w);
                return 0;
            }
            if (w->kakaoBanner.handle_timer(wp)) return 0;
            if (wp == trayRetryTimer) {
                update_tray(*w);
                return 0;
            }
            if (wp == watchTimer && !w->pending) {
                const auto state = guard::protection_status();
                if (state == guard::ProtectionStatus::recoveryRequired) {
                    work(*w, [] {
                        const auto fixed = guard::stop_protection();
                        return fixed == guard::ProtectionResult::ok ? L"중단된 보호를 감지해 Windows 프록시를 복구했습니다."
                                                                    : protection_result(fixed);
                    });
                } else if (state != w->data.protection) {
                    work(*w, [] { return L""; });
                } else if (w->page==Page::ai && !w->pending && w->optionsWindow && IsWindowVisible(w->optionsWindow) &&
                           !IsIconic(w->optionsWindow) && guard::detection::changed(w->analysis)) {
                    redraw_options(*w,true);
                } else if (state == guard::ProtectionStatus::active && w->optionsWindow &&
                           IsWindowVisible(w->optionsWindow) && !IsIconic(w->optionsWindow) &&
                           w->page == Page::history && !w->viewingExceptions) {
                    if (!w->historyReading) {
                        if (auto recent = guard::try_recent_blocks()) apply_history(*w, std::move(*recent));
                    }
                }
            }
            return 0;
        case WM_SIZE:
        case ui::toolbar_rows_changed: layout_main(*w); return 0;
        case WM_GETMINMAXINFO: {
            const auto size = ui::window_size(hwnd, GetDpiForWindow(hwnd), 440, 278);
            reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {size.cx, size.cy};
            return 0;
        }
        case WM_DPICHANGED: ui::apply_dpi_rect(hwnd, *reinterpret_cast<const RECT*>(lp)); tune_main(*w); return 0;
        case WM_SETTINGCHANGE: tune_main(*w); return 0;
        case WM_ERASEBKGND: return 1;
        case WM_PAINT: {
            PAINTSTRUCT paint{};
            const auto dc = BeginPaint(hwnd, &paint);
            RECT bounds{};
            GetClientRect(hwnd, &bounds);
            const auto& c = w->mainUi;
            const auto& colors = c.colors();
            ui::fill(dc, bounds, colors.canvas);
            ui::paint_toolbar(dc, {0, 0, bounds.right, c.px(w->header)}, c, {});
            w->toolbar.paint(dc);
            const auto card = c.rect(24, w->header + 20, c.dip(bounds.right) - 24, w->header + 123);
            ui::fill(dc, card, colors.surface);
            const auto accent = w->data.protection == guard::ProtectionStatus::active ? colors.positive :
                w->data.protection == guard::ProtectionStatus::recoveryRequired ? colors.error : colors.border;
            ui::fill(dc, {card.left, card.top, card.left + c.px(4), card.bottom}, accent);
            ui::draw_tool_icon(dc, c, ui::ToolIcon::shield, {c.px(39), c.px(w->header + 41)}, accent);
            EndPaint(hwnd, &paint);
            return 0;
        }
        case WM_CTLCOLORSTATIC: return control_colors(*w, hwnd, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
        case WM_DRAWITEM:
            if (ui::draw_button(w->mainUi, *reinterpret_cast<const DRAWITEMSTRUCT*>(lp))) return TRUE;
            break;
        case WM_CLOSE:
            if (w->trayAdded) {
                if (w->optionsWindow) ShowWindow(w->optionsWindow, SW_HIDE);
                ShowWindow(hwnd, SW_HIDE);
            } else stop_and_exit(*w);
            return 0;
        case WM_DESTROY: {
            (void)w->kakaoBanner.enable(hwnd, false);
            auto icon = tray_icon(*w);
            if (w->trayAdded) Shell_NotifyIconW(NIM_DELETE, &icon);
            if (w->watching) KillTimer(hwnd, watchTimer);
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, message, wp, lp);
}
bool navigate_options(Window& w,const MSG& msg) {
    if (msg.message!=WM_KEYDOWN || w.pending || !IsWindowEnabled(w.optionsWindow)) return false;
    const auto key=msg.wParam;
    const bool ctrl=GetKeyState(VK_CONTROL)<0;
    const auto& group=active_section(w);
    const int current=static_cast<int>(&group-sections.data());
    const int count=static_cast<int>(sections.size());
    auto focus=GetFocus();
    const int id=GetDlgCtrlID(focus);
    const bool nav=id>=sectionBase && id<sectionBase+count;
    const bool tab=id>=tabBase && id<tabBase+group.count;
    HWND target{};
    if (key==VK_F6 && !ctrl) {
        target=w.nav[current];
        if (nav) {
            auto next=GetNextDlgTabItem(w.optionsWindow,w.tabs.back(),FALSE);
            if (next && IsWindowEnabled(next) && IsWindowVisible(next)) target=next;
        }
    } else if ((ctrl && key>='1' && key<'1'+sections.size()) ||
               (nav && !ctrl && (key==VK_UP || key==VK_DOWN))) {
        const int index=ctrl?int(key-'1'):(id-sectionBase+count+(key==VK_UP?-1:1))%count;
        target=w.nav[index];
        option_command(w,sectionBase+index);
    } else if (group.count>1 && ((ctrl && key==VK_TAB) ||
               (tab && !ctrl && (key==VK_LEFT || key==VK_RIGHT)))) {
        int index=0;
        while (index<group.count && group.pages[index]!=current_view(w)) ++index;
        const bool back=ctrl?GetKeyState(VK_SHIFT)<0:key==VK_LEFT;
        index=((ctrl?index:id-tabBase)+group.count+(back?-1:1))%group.count;
        target=w.tabs[index];
        option_command(w,tabBase+index);
    } else return false;
    if (IsWindowEnabled(target) && IsWindowVisible(target)) {
        SendMessageW(w.optionsWindow,WM_CHANGEUISTATE,MAKEWPARAM(UIS_CLEAR,UISF_HIDEFOCUS),0);
        SetFocus(target);
    }
    return true;
}

} // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int show) {
    const bool trayStart = std::wstring_view(commandLine) == L"--tray";
    const auto rawInstanceLock = CreateMutexW(nullptr, FALSE, L"Local\\FW3GuardDashboard");
    const bool alreadyRunning = GetLastError() == ERROR_ALREADY_EXISTS;
    const std::unique_ptr<void, decltype(&CloseHandle)> instanceLock(rawInstanceLock, CloseHandle);
    if (!instanceLock) return 1;
    if (const auto running = FindWindowW(guard::dashboardWindowClass, nullptr)) {
        if (!trayStart) {
            DWORD owner = 0;
            GetWindowThreadProcessId(running, &owner);
            AllowSetForegroundWindow(owner);
            PostMessageW(running, guard::showDashboard, 0, 0);
        }
        return 0;
    }
    if (alreadyRunning) return 0;
    (void)ui::enable_per_monitor_dpi();
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    WNDCLASSEXW cls{};
    cls.cbSize = sizeof(cls);
    cls.hInstance = instance;
    cls.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    cls.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(101));
    cls.lpszClassName = guard::dashboardWindowClass;
    cls.lpfnWndProc = main_proc;
    if (!RegisterClassExW(&cls)) return 1;
    cls.lpszClassName = optionsClass;
    cls.lpfnWndProc = options_proc;
    if (!RegisterClassExW(&cls)) return 1;
    Window w;
    const auto dpi = GetDpiForSystem();
    const auto hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, guard::dashboardWindowClass, L"FW3 Guard",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT,
        ui::scale(510, dpi), ui::scale(330, dpi), nullptr, nullptr, instance, &w);
    if (!hwnd) return 1;
    work(w, [] { return L""; }, true);
    PostMessageW(hwnd, guard::refreshKakaoBanner, 0, 0);
    ui::show_window(hwnd, dashboardPlacement, trayStart ? SW_HIDE : show);
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        const auto dialog = w.optionsWindow && (message.hwnd == w.optionsWindow || IsChild(w.optionsWindow, message.hwnd))
            ? w.optionsWindow : hwnd;
        if (dialog==w.optionsWindow && navigate_options(w,message)) continue;
        if (!IsDialogMessageW(dialog, &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    return static_cast<int>(message.wParam);
}
