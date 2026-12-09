#include "kakao_banner.hpp"
#include "gui_messages.hpp"
#include "process_image.hpp"
#include "proxy_journal.hpp"
#include <oleacc.h>

#include <algorithm>
#include <cstdlib>
#include <string_view>

namespace fw3::guard {
namespace {

constexpr UINT_PTR scanTimer = 45;
constexpr wchar_t topClass[] = L"EVA_Window_Dblclk";
constexpr wchar_t childClass[] = L"EVA_ChildWindow";
constexpr wchar_t popupClass[] = L"EVA_Window";
constexpr wchar_t adFitClass[] = L"AdFitWebView";
constexpr wchar_t chromiumClass[] = L"Chrome_RenderWidgetHostHWND";
KakaoBanner* watcher = nullptr;

std::filesystem::path marker_path() {
    const auto folder = guard_data_path();
    return folder.empty() ? std::filesystem::path{} : folder / L"kakao-banner.enabled";
}

bool has_class(HWND window, std::wstring_view name) {
    wchar_t value[64]{};
    return GetClassNameW(window, value, static_cast<int>(std::size(value))) && name == value;
}

DWORD process_id(HWND window) {
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    return pid;
}

bool kakao_process(DWORD pid) {
    const auto path = std::filesystem::path(process_image_path(pid)).filename().native();
    return CompareStringOrdinal(path.c_str(), -1, L"KakaoTalk.exe", -1, TRUE) == CSTR_EQUAL;
}

BOOL CALLBACK find_popup_webview(HWND child, LPARAM reference) {
    bool ad = has_class(child, adFitClass);
    if (!ad && has_class(child, chromiumClass)) {
        wchar_t title[32]{};
        GetWindowTextW(child, title, static_cast<int>(std::size(title)));
        ad = std::wstring_view(title) == L"Chrome Legacy Window";
    }
    if (!ad) return TRUE;
    *reinterpret_cast<bool*>(reference) = true;
    return FALSE;
}

BOOL CALLBACK hide_ad_popup(HWND window, LPARAM) {
    if (!IsWindowVisible(window) || GetWindowTextLengthW(window)) return TRUE;
    const auto owner = GetWindow(window, GW_OWNER);
    const auto pid = process_id(window);
    const bool standalone = !owner && has_class(window, popupClass);
    const bool owned = owner && has_class(window, topClass) && has_class(owner, topClass) &&
        GetWindowTextLengthW(owner) && process_id(owner) == pid;
    if (!standalone && !owned) return TRUE;

    // Full-size WebView windows and the much shorter bottom banner use other layouts.
    RECT rect{};
    const auto dpi = static_cast<int>(std::max<UINT>(96, GetDpiForWindow(window)));
    if (!GetWindowRect(window, &rect)) return TRUE;
    const int width = MulDiv(rect.right - rect.left, 96, dpi);
    const int height = MulDiv(rect.bottom - rect.top, 96, dpi);
    if (width < 210 || width > 540 || height < 125 || height > 440 || !kakao_process(pid)) return TRUE;

    bool adWebView = false;
    EnumChildWindows(window, find_popup_webview, reinterpret_cast<LPARAM>(&adWebView));
    if (adWebView) ShowWindowAsync(window, SW_HIDE);
    return TRUE;
}

bool coordinates_close(LONG a, LONG b, LONG margin) { return std::abs(a - b) <= margin; }

bool matching_rect(const RECT& a, const RECT& b, LONG margin) {
    return coordinates_close(a.left, b.left, margin) && coordinates_close(a.top, b.top, margin) &&
        coordinates_close(a.right, b.right, margin) && coordinates_close(a.bottom, b.bottom, margin);
}

bool bottom_slot(HWND window, RECT& slot, LONG& margin) {
    RECT main{}, list{};
    if (!GetWindowRect(window, &main)) return false;
    bool foundList = false;
    for (auto child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (!IsWindowVisible(child) || !has_class(child, childClass)) continue;
        wchar_t title[64]{};
        GetWindowTextW(child, title, static_cast<int>(std::size(title)));
        if (!std::wstring_view(title).starts_with(L"OnlineMainView")) continue;
        if (foundList || !GetWindowRect(child, &list)) return false;
        foundList = true;
    }
    if (!foundList) return false;
    const auto dpi = std::max<UINT>(96, GetDpiForWindow(window));
    margin = MulDiv(5, static_cast<int>(dpi), 96);
    bool foundSlot = false;
    for (auto child = GetWindow(window, GW_CHILD); child; child = GetWindow(child, GW_HWNDNEXT)) {
        if (!IsWindowVisible(child) || !has_class(child, childClass) || GetWindowTextLengthW(child) ||
            GetWindow(child, GW_CHILD)) continue;
        RECT rect{};
        if (!GetWindowRect(child, &rect) || !coordinates_close(rect.left, list.left, margin) ||
            !coordinates_close(rect.right, list.right, margin) || !coordinates_close(rect.top, list.bottom, margin) ||
            !coordinates_close(rect.bottom, main.bottom, margin)) continue;
        const auto height = rect.bottom - rect.top;
        if (height < MulDiv(50, static_cast<int>(dpi), 96) || height > MulDiv(140, static_cast<int>(dpi), 96)) continue;
        if (foundSlot) return false;
        slot = rect;
        foundSlot = true;
    }
    return foundSlot;
}

struct BannerSearch {
    HWND main{};
    HWND banner{};
    DWORD pid{};
    RECT slot{};
    LONG margin{};
};

BOOL CALLBACK find_banner(HWND window, LPARAM reference) {
    auto& result = *reinterpret_cast<BannerSearch*>(reference);
    RECT bounds{};
    if (window == result.main || !IsWindowVisible(window) || !has_class(window, topClass) ||
        process_id(window) != result.pid || !GetWindow(window, GW_CHILD) ||
        !GetWindowRect(window, &bounds) || !matching_rect(bounds, result.slot, result.margin)) return TRUE;
    if (result.banner) {
        result.banner = nullptr;
        return FALSE;
    }
    result.banner = window;
    return TRUE;
}

BOOL CALLBACK find_main(HWND window, LPARAM reference) {
    auto& result = *reinterpret_cast<BannerSearch*>(reference);
    if (!IsWindowVisible(window) || !has_class(window, topClass)) return TRUE;
    RECT slot{};
    LONG margin = 0;
    if (!bottom_slot(window, slot, margin)) return TRUE;
    const auto pid = process_id(window);
    if (!kakao_process(pid)) return TRUE;
    if (result.main) {
        result = {};
        return FALSE;
    }
    result.main = window;
    result.pid = pid;
    result.slot = slot;
    result.margin = margin;
    return TRUE;
}
} // namespace

bool kakao_banner_enabled() {
    const auto path = marker_path();
    if (path.empty()) return false;
    const auto attributes = GetFileAttributesW(path.c_str());
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

bool set_kakao_banner_enabled(bool enabled) {
    const auto path = marker_path();
    if (path.empty()) return false;
    if (enabled) {
        std::error_code error;
        std::filesystem::create_directories(path.parent_path(), error);
        if (error) return false;
        const auto file = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                      nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) return false;
        CloseHandle(file);
    } else if (!DeleteFileW(path.c_str())) {
        const auto error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) return false;
    }
    if (const auto dashboard = FindWindowW(dashboardWindowClass, nullptr)) {
        PostMessageW(dashboard, refreshKakaoBanner, 0, 0);
    }
    return true;
}

KakaoBanner::~KakaoBanner() { disable(); }

bool KakaoBanner::enable(HWND owner, bool enabled) {
    if (!enabled) {
        disable();
        return true;
    }
    if (hook_) return true;
    hook_ = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, window_shown, 0, 0,
                            WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    if (!hook_) return false;
    owner_ = owner;
    watcher = this;
    queue_scan();
    return true;
}

void KakaoBanner::disable() {
    if (!hook_) return;
    watcher = nullptr;
    UnhookWinEvent(hook_);
    KillTimer(owner_, scanTimer);
    hook_ = nullptr;
    owner_ = nullptr;
    scanPending_ = false;
    for (const auto& item : hidden_) {
        if (process_id(item.window) == item.pid && has_class(item.window, topClass) &&
            process_id(item.main) == item.pid && IsWindowVisible(item.main) && !IsIconic(item.main))
            ShowWindowAsync(item.window, SW_SHOWNOACTIVATE);
    }
    hidden_.clear();
}

void KakaoBanner::queue_scan() {
    if (!scanPending_) scanPending_ = SetTimer(owner_, scanTimer, 125, nullptr) != 0;
}

void CALLBACK KakaoBanner::window_shown(HWINEVENTHOOK hook, DWORD, HWND window, LONG object, LONG child, DWORD, DWORD) {
    if (!watcher || watcher->hook_ != hook || object != OBJID_WINDOW || child != CHILDID_SELF || !window) return;
    // The popup's WebView can be shown after its outer window.
    if (has_class(window, adFitClass) || has_class(window, chromiumClass)) window = GetAncestor(window, GA_ROOT);
    if (has_class(window, topClass) || has_class(window, popupClass)) watcher->queue_scan();
}

bool KakaoBanner::handle_timer(UINT_PTR id) {
    if (id != scanTimer) return false;
    if (hook_) {
        KillTimer(owner_, scanTimer);
        scanPending_ = false;
        scan();
    }
    return true;
}

void KakaoBanner::scan() {
    std::erase_if(hidden_, [](const Hidden& item) { return process_id(item.window) != item.pid; });
    EnumWindows(hide_ad_popup, 0);
    BannerSearch result;
    EnumWindows(find_main, reinterpret_cast<LPARAM>(&result));
    if (!result.main) return;
    EnumWindows(find_banner, reinterpret_cast<LPARAM>(&result));
    if (!result.banner || !ShowWindowAsync(result.banner, SW_HIDE)) return;
    if (std::ranges::find(hidden_, result.banner, &Hidden::window) == hidden_.end())
        hidden_.push_back({result.banner, result.main, result.pid});
}

} // namespace fw3::guard
