#pragma once

#include <cstdint>
#include "network_settings.hpp"
#include <string>
#include <string_view>
#include <vector>

namespace fw3::guard {

enum class PortProtocol : std::uint8_t { tcp = 6, udp = 17 };

struct AppPort {
    std::wstring path, appName, processName;
    PortProtocol protocol{};
    std::uint16_t port{};
    std::vector<std::wstring> addresses;
    std::vector<unsigned long> pids;
    bool external{};
    bool blocked{};
};

struct AppPorts {
    std::vector<AppPort> entries;
    bool endpointsReadable{};
    bool rulesReadable{};
    bool policyApplies{};
};

enum class PortResult { ok, invalid, adminRequired, cancelled, unavailable, conflict, policyOverride, stale };

[[nodiscard]] AppPorts read_app_ports(bool includeMicrosoft = false);
[[nodiscard]] PortResult set_app_port_block(std::wstring_view path, PortProtocol protocol, std::uint16_t port, bool block);
[[nodiscard]] PortResult clear_app_port_blocks(bool includeApps = false);
[[nodiscard]] PortResult app_firewall(std::wstring_view path, bool block);
[[nodiscard]] PortResult apply_app_mode(void* owner, std::wstring_view file, AppMode mode);
[[nodiscard]] PortResult prompt_app_port_block(void* owner, const AppPort& port, bool block);
[[nodiscard]] const wchar_t* port_protocol_name(PortProtocol protocol);

} // namespace fw3::guard
