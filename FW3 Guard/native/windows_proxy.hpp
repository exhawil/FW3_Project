#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace fw3::guard {

struct WindowsProxy {
    unsigned long flags = 0;
    std::wstring proxyServer;
    std::wstring proxyBypass;
    std::wstring autoConfigUrl;
    [[nodiscard]] bool has_manual_proxy() const;
    [[nodiscard]] bool has_auto_config() const;
    [[nodiscard]] bool has_auto_detection() const;
    bool operator==(const WindowsProxy&) const = default;
};

[[nodiscard]] std::optional<WindowsProxy> read_windows_proxy();
[[nodiscard]] bool write_windows_proxy(const WindowsProxy& configuration);
[[nodiscard]] WindowsProxy with_guard_pac(const WindowsProxy& previous, std::wstring_view pacUrl);
[[nodiscard]] bool is_guard_pac_revision(std::wstring_view current, std::wstring_view installed);
[[nodiscard]] std::optional<WindowsProxy> restore_guard_pac(const WindowsProxy& current,
    const WindowsProxy& installed, const WindowsProxy& previous);

} // namespace fw3::guard
