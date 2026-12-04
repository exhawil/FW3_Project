#include "windows_proxy.hpp"

#include <windows.h>
#include <wininet.h>

#include <array>
#include <algorithm>

namespace fw3::guard {

bool WindowsProxy::has_manual_proxy() const { return (flags & PROXY_TYPE_PROXY) != 0; }
bool WindowsProxy::has_auto_config() const { return (flags & PROXY_TYPE_AUTO_PROXY_URL) != 0; }
bool WindowsProxy::has_auto_detection() const { return (flags & PROXY_TYPE_AUTO_DETECT) != 0; }

std::optional<WindowsProxy> read_windows_proxy() {
    std::array<INTERNET_PER_CONN_OPTIONW, 4> options{};
    options[0].dwOption = INTERNET_PER_CONN_FLAGS_UI;
    options[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
    options[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
    options[3].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
    INTERNET_PER_CONN_OPTION_LISTW list{};
    list.dwSize = sizeof(list);
    list.dwOptionCount = static_cast<DWORD>(options.size());
    list.pOptions = options.data();
    DWORD size = sizeof(list);
    const bool success = InternetQueryOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, &size) != FALSE;
    WindowsProxy config;
    config.flags = options[0].Value.dwValue;
    std::array<std::wstring*, 3> values{&config.proxyServer, &config.proxyBypass, &config.autoConfigUrl};
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (auto* value = options[index + 1].Value.pszValue) {
            *values[index] = value;
            GlobalFree(value);
        }
    }
    if (!success) return std::nullopt;
    return config;
}

bool write_windows_proxy(const WindowsProxy& config) {
    std::array<INTERNET_PER_CONN_OPTIONW, 4> options{};
    options[0].dwOption = INTERNET_PER_CONN_FLAGS;
    options[0].Value.dwValue = config.flags;
    options[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
    options[1].Value.pszValue = const_cast<wchar_t*>(config.proxyServer.c_str());
    options[2].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
    options[2].Value.pszValue = const_cast<wchar_t*>(config.proxyBypass.c_str());
    options[3].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
    options[3].Value.pszValue = const_cast<wchar_t*>(config.autoConfigUrl.c_str());
    INTERNET_PER_CONN_OPTION_LISTW list{};
    list.dwSize = sizeof(list);
    list.dwOptionCount = static_cast<DWORD>(options.size());
    list.pOptions = options.data();
    if (!InternetSetOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, sizeof(list))) return false;
    InternetSetOptionW(nullptr, INTERNET_OPTION_SETTINGS_CHANGED, nullptr, 0);
    InternetSetOptionW(nullptr, INTERNET_OPTION_PROXY_SETTINGS_CHANGED, nullptr, 0);
    InternetSetOptionW(nullptr, INTERNET_OPTION_REFRESH, nullptr, 0);
    return true;
}

WindowsProxy with_guard_pac(const WindowsProxy& previous, std::wstring_view pacUrl) {
    WindowsProxy config = previous;
    config.flags = (previous.flags & ~PROXY_TYPE_AUTO_DETECT) | PROXY_TYPE_AUTO_PROXY_URL | PROXY_TYPE_DIRECT;
    config.autoConfigUrl = pacUrl;
    return config;
}

std::optional<WindowsProxy> restore_guard_pac(const WindowsProxy& current, const WindowsProxy& installed,
                                              const WindowsProxy& previous) {
    if (!is_guard_pac_revision(current.autoConfigUrl, installed.autoConfigUrl)) return std::nullopt;
    WindowsProxy result = current;
    result.autoConfigUrl = installed.autoConfigUrl;
    if (result == installed) return previous;
    result.autoConfigUrl = previous.autoConfigUrl;
    result.flags &= ~PROXY_TYPE_AUTO_PROXY_URL;
    if (!result.has_manual_proxy()) result.flags |= PROXY_TYPE_DIRECT;
    return result;
}

bool is_guard_pac_revision(std::wstring_view current, std::wstring_view installed) {
    if (current == installed) return true;
    if (!current.starts_with(installed)) return false;
    auto revision = current.substr(installed.size());
    if (!revision.starts_with(L"?v=")) return false;
    revision.remove_prefix(3);
    return !revision.empty() && revision.size() <= 20 &&
           std::ranges::all_of(revision, [](wchar_t c) { return c >= L'0' && c <= L'9'; });
}

} // namespace fw3::guard
